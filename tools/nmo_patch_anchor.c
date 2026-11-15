/**
 * @file nmo_patch_anchor.c
 * @brief Patch anchors: paths of names for the object ids a patch names.
 */

#include "nmo_patch_anchor.h"

#include "nmo_tool_owner.h"
#include "../src/export/export_json_util_internal.h"
#include "behavior/nmo_script_model.h"
#include "format/nmo_object.h"
#include "object/nmo_object_repository.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct anchor_ctx {
    const nmo_script_model_t *model;
    nmo_object_repository_t *repo;
} anchor_ctx_t;

/* printf into a new heap string */
static char *anchor_fmt(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    va_list copy;
    va_copy(copy, args);
    int length = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    char *text = length >= 0 ? malloc((size_t)length + 1u) : NULL;
    if (text != NULL) {
        vsnprintf(text, (size_t)length + 1u, format, args);
    }
    va_end(args);
    return text;
}

static const char *anchor_or(const char *name)
{
    return name != NULL && name[0] != '\0' ? name : "(unnamed)";
}

/* "Name", or "Name(k)" for the k-th (k > 1) of siblings sharing the name, in document order */
static char *anchor_node_name(const anchor_ctx_t *a, const nmo_script_node_t *node)
{
    size_t count = 0;
    const nmo_object_id_t *siblings = NULL;
    size_t first = 0;
    size_t sibling_count = 0;
    if (node->parent_id != 0u) {
        const nmo_script_node_t *parent = nmo_script_model_find_node(a->model, node->parent_id);
        siblings = nmo_script_model_children(a->model, &count);
        first = parent != NULL ? parent->first_child : 0u;
        sibling_count = parent != NULL ? parent->child_count : 0u;
    } else {
        siblings = nmo_script_model_roots(a->model, &sibling_count);
    }
    size_t same = 0;
    size_t position = 0;
    for (size_t i = 0; siblings != NULL && i < sibling_count; i++) {
        const nmo_script_node_t *other = nmo_script_model_find_node(a->model, siblings[first + i]);
        if (other != NULL && strcmp(other->name, node->name) == 0) {
            same++;
            if (other->id == node->id) {
                position = same;
            }
        }
    }
    /* the first of a name stays plain, so adding a namesake later changes no path */
    (void)same;
    return position > 1 ? anchor_fmt("%s(%zu)", anchor_or(node->name), position)
                        : anchor_fmt("%s", anchor_or(node->name));
}

static char *anchor_node_path(const anchor_ctx_t *a, nmo_object_id_t id)
{
    const nmo_script_node_t *node = nmo_script_model_find_node(a->model, id);
    if (node == NULL) {
        return NULL;
    }
    char *name = anchor_node_name(a, node);
    char *parent = node->parent_id != 0u ? anchor_node_path(a, node->parent_id) : NULL;
    char *path = parent != NULL ? anchor_fmt("%s/%s", parent, name) : name;
    if (parent != NULL) {
        free(parent);
        free(name);
    }
    return path;
}

static char *anchor_path(const anchor_ctx_t *a, nmo_object_id_t id);

static char *anchor_owner_path(const anchor_ctx_t *a, nmo_object_id_t owner_id)
{
    char *path = anchor_node_path(a, owner_id);
    if (path == NULL) {
        const nmo_script_operation_t *op = nmo_script_model_find_operation(a->model, owner_id);
        if (op != NULL) {
            char *graph = anchor_node_path(a, op->graph_id);
            path = anchor_fmt("%s/op:%s", graph != NULL ? graph : "?", op->operation_name);
            free(graph);
        }
    }
    return path;
}

static const char *anchor_role(nmo_script_param_role_t role)
{
    switch (role) {
    case NMO_SCRIPT_PARAM_TARGET:           return "target";
    case NMO_SCRIPT_PARAM_INPUT:            return "pin";
    case NMO_SCRIPT_PARAM_OUTPUT:           return "pout";
    case NMO_SCRIPT_PARAM_LOCAL:            return "local";
    case NMO_SCRIPT_PARAM_OPERATION_INPUT:  return "in";
    case NMO_SCRIPT_PARAM_OPERATION_OUTPUT: return "out";
    }
    return "param";
}

/* The path of names of object `id`: a node, an IO, a parameter, an operation, a link, or another object */
static char *anchor_path(const anchor_ctx_t *a, nmo_object_id_t id)
{
    char *path = anchor_node_path(a, id);
    if (path != NULL) {
        return path;
    }
    const nmo_script_io_t *io = nmo_script_model_find_io(a->model, id);
    if (io != NULL) {
        char *owner = anchor_node_path(a, io->node_id);
        path = anchor_fmt("%s.%s.%s", owner != NULL ? owner : "?", io->is_output ? "out" : "in",
                          anchor_or(io->name));
        free(owner);
        return path;
    }
    const nmo_script_param_t *param = nmo_script_model_find_param(a->model, id);
    if (param != NULL && param->owner_id != 0u) {
        /* a name an earlier parameter of the owner (same role) has too: its place among them */
        size_t first = 0, count = 0, all = 0;
        const nmo_script_node_t *node = nmo_script_model_find_node(a->model, param->owner_id);
        const nmo_script_operation_t *op =
            node == NULL ? nmo_script_model_find_operation(a->model, param->owner_id) : NULL;
        if (node != NULL) {
            first = node->first_param;
            count = node->param_count;
        } else if (op != NULL) {
            first = op->first_param;
            count = op->param_count;
        }
        const nmo_script_param_t *params = nmo_script_model_params(a->model, &all);
        size_t position = 0;
        for (size_t i = first; params != NULL && i < first + count && i < all; i++) {
            if (params[i].role == param->role && strcmp(params[i].name, param->name) == 0) {
                position++;
                if (params[i].id == param->id) {
                    break;
                }
            }
        }
        char *owner = anchor_owner_path(a, param->owner_id);
        path = position > 1u
            ? anchor_fmt("%s.%s:%s(%zu)", owner != NULL ? owner : "?", anchor_role(param->role),
                         anchor_or(param->name), position)
            : anchor_fmt("%s.%s:%s", owner != NULL ? owner : "?", anchor_role(param->role),
                         anchor_or(param->name));
        free(owner);
        return path;
    }
    path = anchor_owner_path(a, id);
    if (path != NULL) {
        return path;
    }
    size_t count = 0;
    const nmo_script_link_t *links = nmo_script_model_links(a->model, &count);
    for (size_t i = 0; i < count; i++) {
        if (links[i].id == id) {
            char *from = anchor_path(a, links[i].source_io_id);
            char *to = anchor_path(a, links[i].target_io_id);
            path = anchor_fmt("%s -> %s", from != NULL ? from : "?", to != NULL ? to : "?");
            free(from);
            free(to);
            return path;
        }
    }
    nmo_object_t *object = a->repo != NULL ? nmo_object_repository_find_by_id(a->repo, id) : NULL;
    return object != NULL ? anchor_fmt("%s", anchor_or(nmo_object_get_name(object))) : NULL;
}

typedef struct anchor_ids {
    nmo_object_id_t *ids;
    size_t count, capacity;
    bool failed;
} anchor_ids_t;

static void anchor_push(anchor_ids_t *list, yyjson_mut_val *value)
{
    if (!yyjson_mut_is_uint(value) || yyjson_mut_get_uint(value) == 0u || list->failed) {
        return;
    }
    if (list->count == list->capacity) {
        size_t capacity = list->capacity * 2u + 16u;
        nmo_object_id_t *ids = realloc(list->ids, capacity * sizeof(*ids));
        if (ids == NULL) {
            list->failed = true;
            return;
        }
        list->ids = ids;
        list->capacity = capacity;
    }
    list->ids[list->count++] = (nmo_object_id_t)yyjson_mut_get_uint(value);
}

/* The ids an operation names: its "..._id" fields and "..._ids" lists */
static void anchor_collect(yyjson_mut_val *op, anchor_ids_t *list)
{
    size_t index, max;
    yyjson_mut_val *key, *value;
    yyjson_mut_obj_foreach(op, index, max, key, value) {
        const char *name = yyjson_mut_get_str(key);
        size_t length = name != NULL ? strlen(name) : 0u;
        if (length > 3 && strcmp(name + length - 3, "_id") == 0) {
            anchor_push(list, value);
        } else if (length > 4 && strcmp(name + length - 4, "_ids") == 0 && yyjson_mut_is_arr(value)) {
            size_t item_index, item_max;
            yyjson_mut_val *item;
            yyjson_mut_arr_foreach(value, item_index, item_max, item) {
                anchor_push(list, item);
            }
        }
    }
}

static int anchor_compare(const void *a, const void *b)
{
    nmo_object_id_t x = *(const nmo_object_id_t *)a, y = *(const nmo_object_id_t *)b;
    return x < y ? -1 : x > y;
}

/* The input's objects and their paths, computed when taken: the model borrows
 * object names, which later edits may change and free */
struct nmo_patch_anchor_base {
    nmo_object_id_t *ids; /* sorted */
    char **paths;         /* by ids' order; NULL for an object with none */
    size_t id_count;
};

nmo_status_t nmo_patch_anchor_base_capture(nmo_workspace_t *workspace,
                                           nmo_patch_anchor_base_t **out_base)
{
    *out_base = NULL;
    nmo_patch_anchor_base_t *base = calloc(1, sizeof(*base));
    if (base == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_script_model_t *model = NULL;
    nmo_status_t status = nmo_script_model_build(workspace, &model);
    nmo_object_repository_t *repo = nmo_tool_owner_repository(workspace);
    size_t count = repo != NULL ? nmo_object_repository_get_count(repo) : 0u;
    base->ids = status == NMO_OK && count > 0u ? malloc(count * sizeof(*base->ids)) : NULL;
    if (status == NMO_OK && count > 0u && base->ids == NULL) {
        status = NMO_ERR_NOMEM;
    }
    for (size_t i = 0; status == NMO_OK && i < count; i++) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object != NULL) {
            base->ids[base->id_count++] = nmo_object_get_id(object);
        }
    }
    if (status == NMO_OK) {
        qsort(base->ids, base->id_count, sizeof(*base->ids), anchor_compare);
        base->paths = calloc(base->id_count != 0u ? base->id_count : 1u, sizeof(*base->paths));
        status = base->paths != NULL ? NMO_OK : NMO_ERR_NOMEM;
    }
    anchor_ctx_t a = {.model = model, .repo = repo};
    for (size_t i = 0; status == NMO_OK && i < base->id_count; i++) {
        base->paths[i] = anchor_path(&a, base->ids[i]);
    }
    nmo_script_model_destroy(model);
    if (status != NMO_OK) {
        nmo_patch_anchor_base_free(base);
        return status;
    }
    *out_base = base;
    return NMO_OK;
}

void nmo_patch_anchor_base_free(nmo_patch_anchor_base_t *base)
{
    if (base == NULL) {
        return;
    }
    for (size_t i = 0; base->paths != NULL && i < base->id_count; i++) {
        free(base->paths[i]);
    }
    free(base->paths);
    free(base->ids);
    free(base);
}

static nmo_status_t anchors_add(yyjson_mut_doc *doc, yyjson_mut_val *root,
                                const nmo_script_model_t *model,
                                const nmo_patch_anchor_base_t *base,
                                nmo_workspace_t *workspace)
{
    anchor_ctx_t a = {.model = model, .repo = nmo_tool_owner_repository(workspace)};

    anchor_ids_t list = {0};
    size_t index, max;
    yyjson_mut_val *op;
    yyjson_mut_arr_foreach(yyjson_mut_obj_get(root, "operations"), index, max, op) {
        anchor_collect(op, &list);
    }
    if (list.failed) {
        free(list.ids);
        return NMO_ERR_NOMEM;
    }
    nmo_object_id_t *ids = list.ids;
    size_t count = list.count;
    if (count > 0u) {
        qsort(ids, count, sizeof(*ids), anchor_compare);
    }

    yyjson_mut_val *anchors = yyjson_mut_arr(doc);
    bool ok = anchors != NULL;
    for (size_t i = 0; ok && i < count; i++) {
        if (i > 0 && ids[i] == ids[i - 1]) {
            continue;
        }
        char *path = NULL;
        if (base != NULL) {
            const nmo_object_id_t *found =
                bsearch(&ids[i], base->ids, base->id_count, sizeof(*base->ids), anchor_compare);
            if (found == NULL || base->paths[found - base->ids] == NULL) {
                continue; /* an object an earlier pass made: not in the input */
            }
            size_t length = strlen(base->paths[found - base->ids]);
            path = malloc(length + 1u);
            if (path != NULL) {
                memcpy(path, base->paths[found - base->ids], length + 1u);
            }
        } else {
            path = anchor_path(&a, ids[i]);
        }
        if (path == NULL) {
            continue; /* not an object of the input: an id the patch makes itself */
        }
        yyjson_mut_val *anchor = yyjson_mut_obj(doc);
        /* a path of names in the system code page: {"text", "raw_hex"} when not UTF-8 */
        yyjson_mut_val *path_val = nmo_json_make_text_lossless(doc, path);
        ok = anchor != NULL && path_val != NULL &&
             yyjson_mut_obj_add_uint(doc, anchor, "id", ids[i]) &&
             yyjson_mut_obj_add_val(doc, anchor, "path", path_val) &&
             yyjson_mut_arr_append(anchors, anchor);
        free(path);
    }
    ok = ok && yyjson_mut_obj_add_val(doc, root, "anchors", anchors);
    free(ids);
    return ok ? NMO_OK : NMO_ERR_NOMEM;
}

nmo_status_t nmo_patch_anchors_add(yyjson_mut_doc *doc, yyjson_mut_val *root,
                                   nmo_workspace_t *workspace)
{
    nmo_script_model_t *model = NULL;
    NMO_RETURN_IF_ERROR(nmo_script_model_build(workspace, &model));
    nmo_status_t status = anchors_add(doc, root, model, NULL, workspace);
    nmo_script_model_destroy(model);
    return status;
}

nmo_status_t nmo_patch_anchors_add_from_base(yyjson_mut_doc *doc, yyjson_mut_val *root,
                                             const nmo_patch_anchor_base_t *base,
                                             nmo_workspace_t *workspace)
{
    return anchors_add(doc, root, NULL, base, workspace);
}

bool nmo_patch_anchors_check(const char *patch_path, nmo_workspace_t *workspace)
{
    /* paths as the file names them */
    yyjson_doc *doc = nmo_json_doc_decode_lossless(
        yyjson_read_file(patch_path, YYJSON_READ_ALLOW_INVALID_UNICODE, NULL, NULL));
    yyjson_val *anchors = doc != NULL ? yyjson_obj_get(yyjson_doc_get_root(doc), "anchors") : NULL;
    if (anchors == NULL || yyjson_arr_size(anchors) == 0u) {
        yyjson_doc_free(doc);
        return true;
    }
    nmo_script_model_t *model = NULL;
    if (nmo_script_model_build(workspace, &model) != NMO_OK) {
        fprintf(stderr, "Error: cannot build the script model to check the patch's anchors\n");
        yyjson_doc_free(doc);
        return false;
    }
    anchor_ctx_t a = {.model = model, .repo = nmo_tool_owner_repository(workspace)};
    size_t mismatches = 0;
    size_t index, max;
    yyjson_val *anchor;
    yyjson_arr_foreach(anchors, index, max, anchor) {
        nmo_object_id_t id = (nmo_object_id_t)yyjson_get_uint(yyjson_obj_get(anchor, "id"));
        const char *expected = yyjson_get_str(yyjson_obj_get(anchor, "path"));
        char *actual = anchor_path(&a, id);
        if (expected != NULL && (actual == NULL || strcmp(actual, expected) != 0)) {
            if (mismatches++ == 0) {
                fprintf(stderr, "Error: the patch was made for another file: its objects are not "
                                "where it expects them\n");
            }
            fprintf(stderr, "  #%u: expected %s, found %s\n", (unsigned)id, expected,
                    actual != NULL ? actual : "no such object");
        }
        free(actual);
    }
    nmo_script_model_destroy(model);
    yyjson_doc_free(doc);
    return mismatches == 0;
}
