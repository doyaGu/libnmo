/**
 * @file script_model_path.c
 * @brief Paths of names of the objects of a script model: what patch anchors
 *        record, and how a copy from another file finds an object by place.
 */

#include "behavior/nmo_script_model.h"
#include "format/nmo_object.h"
#include "object/nmo_object_repository.h"
#include "../runtime/runtime_internal.h"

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

char *nmo_script_model_path(const nmo_script_model_t *model, nmo_workspace_t *workspace,
                            nmo_object_id_t id)
{
    if (model == NULL || id == 0u) {
        return NULL;
    }
    anchor_ctx_t a = {.model = model,
                      .repo = workspace != NULL ? nmo_workspace_internal_repository(workspace)
                                                : NULL};
    return anchor_path(&a, id);
}
