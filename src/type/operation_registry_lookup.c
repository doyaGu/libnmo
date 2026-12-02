/**
 * @file operation_registry_lookup.c
 * @brief Operation lookup, execution, and registry statistics.
 */

#include "type/nmo_operation_system.h"
#include "operation_registry_internal.h"
#include "core/nmo_arena.h"
#include "core/nmo_arena_array.h"
#include "core/nmo_hash_table.h"
#include "core/nmo_logger.h"
#include "core/nmo_guid.h"
#include <string.h>
#include <stdlib.h>

/* ============================================================================
 * Operation Lookup
 * ============================================================================ */

/**
 * @brief Find best matching cell (any result type, highest priority)
 */
static const nmo_operation_tree_cell_t *find_cell_best(
    const nmo_operation_p2_layer_t *p2_layer
) {
    if (p2_layer->cells.count == 0) {
        return NULL;
    }

    /* Return first cell (or highest priority if we track that) */
    const nmo_operation_tree_cell_t *best_cell = (const nmo_operation_tree_cell_t *)nmo_arena_array_get(&p2_layer->cells, 0);
    uint32_t best_priority = best_cell->desc.priority;

    for (size_t i = 1; i < p2_layer->cells.count; i++) {
        const nmo_operation_tree_cell_t *cell = (const nmo_operation_tree_cell_t *)nmo_arena_array_get(&p2_layer->cells, i);
        if (cell->desc.priority > best_priority) {
            best_cell = cell;
            best_priority = cell->desc.priority;
        }
    }

    return best_cell;
}

/**
 * @brief Find exact cell by result type GUID
 */
static const nmo_operation_tree_cell_t *find_cell_by_result(
    const nmo_operation_p2_layer_t *p2_layer,
    nmo_guid_t result_type_guid
) {
    if (!p2_layer || p2_layer->cells.count == 0) {
        return NULL;
    }

    for (size_t i = 0; i < p2_layer->cells.count; i++) {
        const nmo_operation_tree_cell_t *cell = (const nmo_operation_tree_cell_t *)nmo_arena_array_get(&p2_layer->cells, i);
        if (nmo_guid_equals(cell->desc.result_type_guid, result_type_guid)) {
            return cell;
        }
    }

    return NULL;
}

static nmo_status_t find_p2_layer(
    nmo_operation_registry_t *registry,
    const nmo_guid_t *operation_guid,
    const nmo_type_descriptor_t *p1_type,
    const nmo_type_descriptor_t *p2_type,
    const nmo_type_registry_t *type_registry,
    const nmo_operation_p2_layer_t **out_p2_layer
) {
    if (!registry || !operation_guid || !p1_type || !out_p2_layer) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "Invalid parameters");
    }

    *out_p2_layer = NULL;

    /* Step 1: Find operation family by GUID (O(1) hash lookup) */
    uint32_t family_index = 0;
    if (nmo_hash_table_get(registry->family_map, operation_guid, &family_index) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                    "Operation family not found");
    }

    const nmo_operation_family_t *family = *(nmo_operation_family_t **)nmo_arena_array_get(&registry->families, family_index);
    if (!family) {
        NMO_RETURN_ERROR(NMO_ERR_INTERNAL, NMO_SEVERITY_ERROR,
                                "Family index points to NULL");
    }

    /* Step 2: Find P1 layer by type GUID (linear search with inheritance fallback) */
    const nmo_operation_p1_layer_t *p1_layer = NULL;
    const nmo_operation_p1_layer_t *compatible_p1_layer = NULL;
    int32_t best_p1_depth = -1;

    /* First try exact match */
    for (size_t i = 0; i < family->p1_layers.count; i++) {
        nmo_operation_p1_layer_t *candidate = (nmo_operation_p1_layer_t *)nmo_arena_array_get(&family->p1_layers, i);
        if (nmo_guid_equals(candidate->p1_type_guid, p1_type->guid)) {
            p1_layer = candidate;
            break;
        }
    }

    /* If no exact match and type_registry available, try inheritance matching */
    if (!p1_layer && type_registry) {
        nmo_type_id_t p1_type_id = nmo_type_registry_guid_to_type_id(
            type_registry, p1_type->guid);

        if (p1_type_id != NMO_TYPE_ID_INVALID) {
            /* Find best compatible type (closest parent) */
            for (size_t i = 0; i < family->p1_layers.count; i++) {
                nmo_operation_p1_layer_t *candidate = (nmo_operation_p1_layer_t *)nmo_arena_array_get(&family->p1_layers, i);
                nmo_type_id_t candidate_id = nmo_type_registry_guid_to_type_id(
                    type_registry, candidate->p1_type_guid);

                if (candidate_id != NMO_TYPE_ID_INVALID) {
                    /* Check if p1_type derives from candidate */
                    int32_t depth = nmo_type_get_derivation_depth(
                        (nmo_type_registry_t *)type_registry, p1_type_id, candidate_id);

                    /* Update if better match (closer parent = lower depth) */
                    if (depth >= 0 && (best_p1_depth < 0 || depth < best_p1_depth)) {
                        compatible_p1_layer = candidate;
                        best_p1_depth = depth;
                    }
                }
            }

            p1_layer = compatible_p1_layer;
        }
    }

    if (!p1_layer) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                                "P1 type not found in family (no compatible type)");
    }

    /* Step 3: Find P2 layer by type GUID (linear search with inheritance fallback) */
    nmo_guid_t p2_guid = p2_type ? p2_type->guid : (nmo_guid_t){0, 0};
    const nmo_operation_p2_layer_t *p2_layer = NULL;
    const nmo_operation_p2_layer_t *compatible_p2_layer = NULL;
    int32_t best_p2_depth = -1;

    /* First try exact match */
    for (size_t i = 0; i < p1_layer->p2_layers.count; i++) {
        nmo_operation_p2_layer_t *candidate = (nmo_operation_p2_layer_t *)nmo_arena_array_get(&p1_layer->p2_layers, i);
        if (nmo_guid_equals(candidate->p2_type_guid, p2_guid)) {
            p2_layer = candidate;
            break;
        }
    }

    /* If no exact match and type_registry available, try inheritance matching */
    if (!p2_layer && p2_type && type_registry) {
        nmo_type_id_t p2_type_id = nmo_type_registry_guid_to_type_id(
            type_registry, p2_guid);

        if (p2_type_id != NMO_TYPE_ID_INVALID) {
            /* Find best compatible type (closest parent) */
            for (size_t i = 0; i < p1_layer->p2_layers.count; i++) {
                nmo_operation_p2_layer_t *candidate = (nmo_operation_p2_layer_t *)nmo_arena_array_get(&p1_layer->p2_layers, i);
                nmo_type_id_t candidate_id = nmo_type_registry_guid_to_type_id(
                    type_registry, candidate->p2_type_guid);

                if (candidate_id != NMO_TYPE_ID_INVALID) {
                    /* Check if p2_type derives from candidate */
                    int32_t depth = nmo_type_get_derivation_depth(
                        (nmo_type_registry_t *)type_registry, p2_type_id, candidate_id);

                    /* Update if better match (closer parent = lower depth) */
                    if (depth >= 0 && (best_p2_depth < 0 || depth < best_p2_depth)) {
                        compatible_p2_layer = candidate;
                        best_p2_depth = depth;
                    }
                }
            }

            p2_layer = compatible_p2_layer;
        }
    }

    if (!p2_layer) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                                "P2 type not found in P1 layer (no compatible type)");
    }

    *out_p2_layer = p2_layer;
    NMO_RETURN_OK();
}

nmo_status_t nmo_operation_registry_find_typed(
    nmo_operation_registry_t *registry,
    const nmo_guid_t *operation_guid,
    const nmo_type_descriptor_t *p1_type,
    const nmo_type_descriptor_t *p2_type,
    const nmo_type_descriptor_t *result_type,
    const nmo_type_registry_t *type_registry,
    const nmo_operation_tree_cell_t **out_cell
) {
    if (!registry || !operation_guid || !p1_type || !result_type || !out_cell) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "Invalid parameters");
    }

    *out_cell = NULL;
    registry->total_lookups++;

    if (type_registry) {
        nmo_operation_registry_ensure_lookup_cache(registry, type_registry);

        nmo_type_id_t p1_id = nmo_type_registry_guid_to_type_id(type_registry, p1_type->guid);
        nmo_type_id_t p2_id = NMO_TYPE_ID_INVALID;
        if (p2_type) {
            p2_id = nmo_type_registry_guid_to_type_id(type_registry, p2_type->guid);
        }

        if (p1_id != NMO_TYPE_ID_INVALID &&
            (p2_type == NULL || p2_id != NMO_TYPE_ID_INVALID)) {
            nmo_operation_cache_key_t key = {
                .operation_guid = *operation_guid,
                .p1_type_id = p1_id,
                .p2_type_id = p2_id,
                .result_type_guid = (nmo_guid_t){0, 0}
            };
            const nmo_operation_tree_cell_t *cached_cell = NULL;
            if (registry->lookup_cache &&
                nmo_hash_table_get(registry->lookup_cache, &key, &cached_cell) == NMO_OK) {
                nmo_operation_tree_cell_t *mutable_cell = (nmo_operation_tree_cell_t *)cached_cell;
                mutable_cell->call_count++;
                registry->cache_hits++;
                *out_cell = cached_cell;
                return NMO_OK;
            }
        }
    }

    if (type_registry) {
        nmo_operation_registry_ensure_lookup_cache(registry, type_registry);

        nmo_type_id_t p1_id = nmo_type_registry_guid_to_type_id(type_registry, p1_type->guid);
        nmo_type_id_t p2_id = NMO_TYPE_ID_INVALID;
        if (p2_type) {
            p2_id = nmo_type_registry_guid_to_type_id(type_registry, p2_type->guid);
        }

        if (p1_id != NMO_TYPE_ID_INVALID &&
            (p2_type == NULL || p2_id != NMO_TYPE_ID_INVALID)) {
            nmo_operation_cache_key_t key = {
                .operation_guid = *operation_guid,
                .p1_type_id = p1_id,
                .p2_type_id = p2_id,
                .result_type_guid = result_type->guid
            };
            const nmo_operation_tree_cell_t *cached_cell = NULL;
            if (registry->lookup_cache &&
                nmo_hash_table_get(registry->lookup_cache, &key, &cached_cell) == NMO_OK) {
                nmo_operation_tree_cell_t *mutable_cell = (nmo_operation_tree_cell_t *)cached_cell;
                mutable_cell->call_count++;
                registry->cache_hits++;
                *out_cell = cached_cell;
                return NMO_OK;
            }
        }
    }

    const nmo_operation_p2_layer_t *p2_layer = NULL;
    nmo_status_t layer_result = find_p2_layer(
        registry, operation_guid, p1_type, p2_type, type_registry, &p2_layer);
    if (layer_result != NMO_OK) {
        return layer_result;
    }

    const nmo_operation_tree_cell_t *cell = find_cell_by_result(p2_layer, result_type->guid);
    if (!cell) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                                "No operation cell found for requested result type");
    }

    /* Update statistics (mutable cast for statistics) */
    nmo_operation_tree_cell_t *mutable_cell = (nmo_operation_tree_cell_t *)cell;
    mutable_cell->call_count++;

    *out_cell = cell;
    if (type_registry) {
        nmo_type_id_t p1_id = nmo_type_registry_guid_to_type_id(type_registry, p1_type->guid);
        nmo_type_id_t p2_id = NMO_TYPE_ID_INVALID;
        if (p2_type) {
            p2_id = nmo_type_registry_guid_to_type_id(type_registry, p2_type->guid);
        }

        if (p1_id != NMO_TYPE_ID_INVALID &&
            (p2_type == NULL || p2_id != NMO_TYPE_ID_INVALID)) {
            nmo_operation_cache_key_t key = {
                .operation_guid = *operation_guid,
                .p1_type_id = p1_id,
                .p2_type_id = p2_id,
                .result_type_guid = result_type->guid
            };
            if (registry->lookup_cache) {
                nmo_hash_table_insert(registry->lookup_cache, &key, &cell);
            }
        }
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_operation_registry_find(
    nmo_operation_registry_t *registry,
    const nmo_guid_t *operation_guid,
    const nmo_type_descriptor_t *p1_type,
    const nmo_type_descriptor_t *p2_type,
    const nmo_type_registry_t *type_registry,
    const nmo_operation_tree_cell_t **out_cell
) {
    if (!registry || !operation_guid || !p1_type || !out_cell) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "Invalid parameters");
    }

    *out_cell = NULL;
    registry->total_lookups++;

    if (type_registry) {
        nmo_operation_registry_ensure_lookup_cache(registry, type_registry);

        nmo_type_id_t p1_id = nmo_type_registry_guid_to_type_id(type_registry, p1_type->guid);
        nmo_type_id_t p2_id = NMO_TYPE_ID_INVALID;
        if (p2_type) {
            p2_id = nmo_type_registry_guid_to_type_id(type_registry, p2_type->guid);
        }

        if (p1_id != NMO_TYPE_ID_INVALID && (p2_type == NULL || p2_id != NMO_TYPE_ID_INVALID)) {
            nmo_operation_cache_key_t key = {
                .operation_guid = *operation_guid,
                .p1_type_id = p1_id,
                .p2_type_id = p2_id,
                .result_type_guid = (nmo_guid_t){0, 0},
            };

            const nmo_operation_tree_cell_t *cached_cell = NULL;
            if (registry->lookup_cache &&
                nmo_hash_table_get(registry->lookup_cache, &key, &cached_cell) == NMO_OK &&
                cached_cell) {
                registry->cache_hits++;

                nmo_operation_tree_cell_t *mutable_cell = (nmo_operation_tree_cell_t *)cached_cell;
                mutable_cell->call_count++;

                *out_cell = cached_cell;
                NMO_RETURN_OK();
            }
        }
    }

    /* Step 1: Find operation family by GUID (O(1) hash lookup) */
    uint32_t family_index = 0;
    if (nmo_hash_table_get(registry->family_map, operation_guid, &family_index) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                    "Operation family not found");
    }

    const nmo_operation_family_t *family = *(nmo_operation_family_t **)nmo_arena_array_get(&registry->families, family_index);
    if (!family) {
        NMO_RETURN_ERROR(NMO_ERR_INTERNAL, NMO_SEVERITY_ERROR,
                                "Family index points to NULL");
    }

    /* Step 2: Find P1 layer by type GUID (linear search with inheritance fallback) */
    const nmo_operation_p1_layer_t *p1_layer = NULL;
    const nmo_operation_p1_layer_t *compatible_p1_layer = NULL;
    int32_t best_p1_depth = -1;

    /* First try exact match */
    for (size_t i = 0; i < family->p1_layers.count; i++) {
        nmo_operation_p1_layer_t *candidate = (nmo_operation_p1_layer_t *)nmo_arena_array_get(&family->p1_layers, i);
        if (nmo_guid_equals(candidate->p1_type_guid, p1_type->guid)) {
            p1_layer = candidate;
            break;
        }
    }

    /* If no exact match and type_registry available, try inheritance matching */
    if (!p1_layer && type_registry) {
        nmo_type_id_t p1_type_id = nmo_type_registry_guid_to_type_id(
            type_registry, p1_type->guid);

        if (p1_type_id != NMO_TYPE_ID_INVALID) {
            /* Find best compatible type (closest parent) */
            for (size_t i = 0; i < family->p1_layers.count; i++) {
                nmo_operation_p1_layer_t *candidate = (nmo_operation_p1_layer_t *)nmo_arena_array_get(&family->p1_layers, i);
                nmo_type_id_t candidate_id = nmo_type_registry_guid_to_type_id(
                    type_registry, candidate->p1_type_guid);

                if (candidate_id != NMO_TYPE_ID_INVALID) {
                    /* Check if p1_type derives from candidate */
                    int32_t depth = nmo_type_get_derivation_depth(
                        (nmo_type_registry_t *)type_registry, p1_type_id, candidate_id);

                    /* Update if better match (closer parent = lower depth) */
                    if (depth >= 0 && (best_p1_depth < 0 || depth < best_p1_depth)) {
                        compatible_p1_layer = candidate;
                        best_p1_depth = depth;
                    }
                }
            }

            p1_layer = compatible_p1_layer;
        }
    }

    if (!p1_layer) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                                "P1 type not found in family (no compatible type)");
    }

    /* Step 3: Find P2 layer by type GUID (linear search with inheritance fallback) */
    nmo_guid_t p2_guid = p2_type ? p2_type->guid : (nmo_guid_t){0, 0};
    const nmo_operation_p2_layer_t *p2_layer = NULL;
    const nmo_operation_p2_layer_t *compatible_p2_layer = NULL;
    int32_t best_p2_depth = -1;

    /* First try exact match */
    for (size_t i = 0; i < p1_layer->p2_layers.count; i++) {
        nmo_operation_p2_layer_t *candidate = (nmo_operation_p2_layer_t *)nmo_arena_array_get(&p1_layer->p2_layers, i);
        if (nmo_guid_equals(candidate->p2_type_guid, p2_guid)) {
            p2_layer = candidate;
            break;
        }
    }

    /* If no exact match and type_registry available, try inheritance matching */
    if (!p2_layer && p2_type && type_registry) {
        nmo_type_id_t p2_type_id = nmo_type_registry_guid_to_type_id(
            type_registry, p2_guid);

        if (p2_type_id != NMO_TYPE_ID_INVALID) {
            /* Find best compatible type (closest parent) */
            for (size_t i = 0; i < p1_layer->p2_layers.count; i++) {
                nmo_operation_p2_layer_t *candidate = (nmo_operation_p2_layer_t *)nmo_arena_array_get(&p1_layer->p2_layers, i);
                nmo_type_id_t candidate_id = nmo_type_registry_guid_to_type_id(
                    type_registry, candidate->p2_type_guid);

                if (candidate_id != NMO_TYPE_ID_INVALID) {
                    /* Check if p2_type derives from candidate */
                    int32_t depth = nmo_type_get_derivation_depth(
                        (nmo_type_registry_t *)type_registry, p2_type_id, candidate_id);

                    /* Update if better match (closer parent = lower depth) */
                    if (depth >= 0 && (best_p2_depth < 0 || depth < best_p2_depth)) {
                        compatible_p2_layer = candidate;
                        best_p2_depth = depth;
                    }
                }
            }

            p2_layer = compatible_p2_layer;
        }
    }

    if (!p2_layer) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                                "P2 type not found in P1 layer (no compatible type)");
    }

    /* Step 4: Find operation cell (best match) */
    const nmo_operation_tree_cell_t *cell = find_cell_best(p2_layer);
    if (!cell) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                                "No operation cell found in P2 layer");
    }

    /* Update statistics (mutable cast for statistics) */
    nmo_operation_tree_cell_t *mutable_cell = (nmo_operation_tree_cell_t *)cell;
    mutable_cell->call_count++;

    *out_cell = cell;
    if (type_registry) {
        nmo_type_id_t p1_id = nmo_type_registry_guid_to_type_id(type_registry, p1_type->guid);
        nmo_type_id_t p2_id = NMO_TYPE_ID_INVALID;
        if (p2_type) {
            p2_id = nmo_type_registry_guid_to_type_id(type_registry, p2_type->guid);
        }

        if (p1_id != NMO_TYPE_ID_INVALID &&
            (p2_type == NULL || p2_id != NMO_TYPE_ID_INVALID)) {
            nmo_operation_cache_key_t key = {
                .operation_guid = *operation_guid,
                .p1_type_id = p1_id,
                .p2_type_id = p2_id,
                .result_type_guid = (nmo_guid_t){0, 0}
            };
            if (registry->lookup_cache) {
                nmo_hash_table_insert(registry->lookup_cache, &key, &cell);
            }
        }
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_operation_registry_execute(
    nmo_operation_registry_t *registry,
    const nmo_guid_t *operation_guid,
    const void *p1_data,
    const nmo_type_descriptor_t *p1_type,
    const void *p2_data,
    const nmo_type_descriptor_t *p2_type,
    void *result_data,
    const nmo_type_descriptor_t *result_type,
    const nmo_type_registry_t *type_registry
) {
    if (!registry || !operation_guid || !p1_data || !p1_type || !result_data || !result_type) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "Invalid parameters");
    }

    /* Find operation */
    const nmo_operation_tree_cell_t *cell = NULL;
    nmo_status_t result = nmo_operation_registry_find_typed(
        registry, operation_guid, p1_type, p2_type, result_type, type_registry, &cell
    );

    if (result != NMO_OK) {
        return result;
    }

    if (!cell) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                                "Operation not found");
    }
    if (!cell->desc.function) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_IMPLEMENTED, NMO_SEVERITY_ERROR,
                                "Operation '%s' has no implementation",
                                cell->desc.name ? cell->desc.name : "<unnamed>");
    }

    /* Execute operation */
    return cell->desc.function(
        p1_data, p1_type,
        p2_data, p2_type,
        result_data, result_type,
        cell->desc.user_data
    );
}

/* ============================================================================
 * Query and Enumeration
 * ============================================================================ */

const nmo_operation_family_t *nmo_operation_registry_get_family(
    const nmo_operation_registry_t *registry,
    const nmo_guid_t *operation_guid
) {
    if (!registry || !operation_guid) {
        return NULL;
    }

    /* Lookup in hash map */
    uint32_t family_index = 0;
    if (nmo_hash_table_get(registry->family_map, operation_guid, &family_index) != NMO_OK) {
        return NULL;
    }

    if (family_index >= registry->families.count) {
        return NULL;
    }

    return *(nmo_operation_family_t **)nmo_arena_array_get(&registry->families, family_index);
}

nmo_status_t nmo_operation_family_enumerate(
    const nmo_operation_family_t *family,
    nmo_operation_enum_fn callback,
    void *user_data
) {
    if (!family || !callback) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "Invalid parameters");
    }

    /* Enumerate all operations in family (3-level nested loop) */
    for (size_t i = 0; i < family->p1_layers.count; i++) {
        const nmo_operation_p1_layer_t *p1_layer = (const nmo_operation_p1_layer_t *)nmo_arena_array_get(&family->p1_layers, i);

        for (size_t j = 0; j < p1_layer->p2_layers.count; j++) {
            const nmo_operation_p2_layer_t *p2_layer = (const nmo_operation_p2_layer_t *)nmo_arena_array_get(&p1_layer->p2_layers, j);

            for (size_t k = 0; k < p2_layer->cells.count; k++) {
                const nmo_operation_tree_cell_t *cell = (const nmo_operation_tree_cell_t *)nmo_arena_array_get(&p2_layer->cells, k);

                nmo_status_t result = callback(cell, user_data);
                if (result != NMO_OK) {
                    return result;  /* Stop on error */
                }
            }
        }
    }

    NMO_RETURN_OK();
}

/* ============================================================================
 * Statistics and Debugging
 * ============================================================================ */

void nmo_operation_registry_get_stats(
    const nmo_operation_registry_t *registry,
    uint64_t *out_total_operations,
    uint64_t *out_total_lookups,
    uint64_t *out_cache_hits
) {
    if (!registry) {
        return;
    }

    if (out_total_operations) {
        *out_total_operations = registry->total_operations;
    }
    if (out_total_lookups) {
        *out_total_lookups = registry->total_lookups;
    }
    if (out_cache_hits) {
        *out_cache_hits = registry->cache_hits;
    }
}

void nmo_operation_registry_debug_print(
    const nmo_operation_registry_t *registry,
    nmo_logger_t *logger
) {
    if (!registry || !logger) {
        return;
    }

    nmo_log_info(logger, "=== Operation Registry Debug ===");
    nmo_log_info(logger, "Total families: %zu", registry->families.count);
    nmo_log_info(logger, "Total operations: %llu",
                 (unsigned long long)registry->total_operations);
    nmo_log_info(logger, "Total lookups: %llu",
                 (unsigned long long)registry->total_lookups);

    for (size_t i = 0; i < registry->families.count; i++) {
        const nmo_operation_family_t *family = *(nmo_operation_family_t **)nmo_arena_array_get(&registry->families, i);
        if (!family) continue;

        nmo_log_info(logger, "\nFamily: %s", family->name ? family->name : "Unknown");
        nmo_log_info(logger, "  Total operations: %llu",
                     (unsigned long long)family->total_operations);
        nmo_log_info(logger, "  P1 layers: %zu", family->p1_layers.count);

        for (size_t j = 0; j < family->p1_layers.count; j++) {
            const nmo_operation_p1_layer_t *p1_layer = (const nmo_operation_p1_layer_t *)nmo_arena_array_get(&family->p1_layers, j);
            nmo_log_info(logger, "    P1 layer %zu: %zu P2 layers", j, p1_layer->p2_layers.count);

            for (size_t k = 0; k < p1_layer->p2_layers.count; k++) {
                const nmo_operation_p2_layer_t *p2_layer = (const nmo_operation_p2_layer_t *)nmo_arena_array_get(&p1_layer->p2_layers, k);
                nmo_log_info(logger, "      P2 layer %zu: %zu cells", k, p2_layer->cells.count);

                for (size_t m = 0; m < p2_layer->cells.count; m++) {
                    const nmo_operation_tree_cell_t *cell = (const nmo_operation_tree_cell_t *)nmo_arena_array_get(&p2_layer->cells, m);
                    nmo_log_info(logger, "        Cell %zu: %s (calls: %llu, priority: %u)",
                                m, cell->desc.name ? cell->desc.name : "Unknown",
                                (unsigned long long)cell->call_count,
                                cell->desc.priority);
                }
            }
        }
    }
}
