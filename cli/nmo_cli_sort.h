/**
 * @file nmo_cli_sort.h
 * @brief Shared sort key parsing for CLI list commands
 */

#ifndef NMO_CLI_SORT_H
#define NMO_CLI_SORT_H

#include <stdbool.h>
#include <stddef.h>

struct nmo_cmd_ctx;
struct nmo_object;

typedef enum nmo_cli_sort_key {
    NMO_CLI_SORT_NONE = 0,
    NMO_CLI_SORT_ID,
    NMO_CLI_SORT_NAME,
    NMO_CLI_SORT_CLASS,
    NMO_CLI_SORT_SIZE,
    NMO_CLI_SORT_COUNT,
} nmo_cli_sort_key_t;

typedef struct nmo_cli_object_sort_opts {
    nmo_cli_sort_key_t key;
    bool reverse;
    bool case_insensitive_name;
    bool stable;
    const struct nmo_cmd_ctx *ctx; /* required only for NMO_CLI_SORT_CLASS */
} nmo_cli_object_sort_opts_t;

/* Parse sort key from string. Returns NMO_CLI_SORT_NONE on unrecognized input. */
nmo_cli_sort_key_t nmo_cli_parse_sort_key(const char *str);

/* Sort an array of nmo_object_t* in place according to opts. */
void nmo_cli_sort_objects(struct nmo_object **objects,
                          size_t count,
                          const nmo_cli_object_sort_opts_t *opts);

#endif /* NMO_CLI_SORT_H */
