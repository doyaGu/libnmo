/**
 * @file nmo_cli_sort.c
 * @brief Shared sort key parsing for CLI list commands
 */

#include "nmo_cli_sort.h"
#include "nmo_cmd_core.h"
#include "nmo_tool_common.h"

#include <stdlib.h>
#include <string.h>

nmo_cli_sort_key_t nmo_cli_parse_sort_key(const char *str) {
    if (!str) return NMO_CLI_SORT_NONE;
    if (strcmp(str, "id") == 0)    return NMO_CLI_SORT_ID;
    if (strcmp(str, "name") == 0)  return NMO_CLI_SORT_NAME;
    if (strcmp(str, "class") == 0) return NMO_CLI_SORT_CLASS;
    if (strcmp(str, "size") == 0)  return NMO_CLI_SORT_SIZE;
    if (strcmp(str, "count") == 0) return NMO_CLI_SORT_COUNT;
    return NMO_CLI_SORT_NONE;
}

static const nmo_cli_object_sort_opts_t *s_obj_sort_opts;

static int compare_objects_with_opts(nmo_object_t *oa,
                                     nmo_object_t *ob,
                                     const nmo_cli_object_sort_opts_t *opts)
{
    int cmp = 0;
    switch (opts->key) {
        case NMO_CLI_SORT_NAME: {
            const char *na = nmo_object_get_name(oa);
            const char *nb = nmo_object_get_name(ob);
            if (!na) na = "";
            if (!nb) nb = "";
            cmp = opts->case_insensitive_name
                ? nmo_tool_stricmp(na, nb)
                : strcmp(na, nb);
            break;
        }
        case NMO_CLI_SORT_CLASS: {
            const char *ca = opts->ctx
                ? nmo_core_class_name(opts->ctx, nmo_object_get_class_id(oa))
                : NULL;
            const char *cb = opts->ctx
                ? nmo_core_class_name(opts->ctx, nmo_object_get_class_id(ob))
                : NULL;
            if (!ca) ca = "";
            if (!cb) cb = "";
            cmp = strcmp(ca, cb);
            break;
        }
        case NMO_CLI_SORT_SIZE: {
            nmo_chunk_t *ca = nmo_object_get_chunk(oa);
            nmo_chunk_t *cb = nmo_object_get_chunk(ob);
            size_t sa = ca ? nmo_chunk_get_data_size(ca) : 0;
            size_t sb = cb ? nmo_chunk_get_data_size(cb) : 0;
            cmp = (sa > sb) - (sa < sb);
            break;
        }
        case NMO_CLI_SORT_ID:
        default: {
            uint32_t ia = nmo_object_get_id(oa);
            uint32_t ib = nmo_object_get_id(ob);
            cmp = (ia > ib) - (ia < ib);
            break;
        }
    }
    return opts->reverse ? -cmp : cmp;
}

static int qsort_object_cmp(const void *a, const void *b) {
    nmo_object_t *oa = *(nmo_object_t *const *)a;
    nmo_object_t *ob = *(nmo_object_t *const *)b;
    return compare_objects_with_opts(oa, ob, s_obj_sort_opts);
}

void nmo_cli_sort_objects(nmo_object_t **objects,
                          size_t count,
                          const nmo_cli_object_sort_opts_t *opts)
{
    if (!objects || count <= 1 || !opts) {
        return;
    }
    if (opts->key != NMO_CLI_SORT_ID && opts->key != NMO_CLI_SORT_NAME &&
        opts->key != NMO_CLI_SORT_CLASS && opts->key != NMO_CLI_SORT_SIZE) {
        return;
    }
    if (opts->stable) {
        for (size_t i = 1; i < count; ++i) {
            nmo_object_t *cur = objects[i];
            size_t j = i;
            while (j > 0 && compare_objects_with_opts(objects[j - 1], cur, opts) > 0) {
                objects[j] = objects[j - 1];
                --j;
            }
            objects[j] = cur;
        }
        return;
    }
    s_obj_sort_opts = opts;
    qsort(objects, count, sizeof(objects[0]), qsort_object_cmp);
    s_obj_sort_opts = NULL;
}
