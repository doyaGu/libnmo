/**
 * @file nmo_id_remap.c
 * @brief ID remapping implementation
 */

#include "format/nmo_id_remap.h"
#include "core/nmo_error.h"
#include "../core/arena_internal.h"
#include <string.h>

#define INITIAL_CAPACITY 32

nmo_id_remap_t *nmo_id_remap_create(nmo_arena_t *arena) {
    if (!arena) return NULL;

    nmo_id_remap_t *remap = (nmo_id_remap_t *) nmo_arena_alloc(arena, sizeof(nmo_id_remap_t), 8);
    if (!remap) return NULL;

    remap->entries = (nmo_id_remap_entry_t *) nmo_arena_alloc(arena, sizeof(nmo_id_remap_entry_t) * INITIAL_CAPACITY, 8);
    if (!remap->entries) return NULL;

    remap->count = 0;
    remap->capacity = INITIAL_CAPACITY;
    remap->arena = arena;
    remap->lookup = NULL;
    remap->lookup_capacity = 0;
    remap->needs_scan = 0;

    return remap;
}

nmo_status_t nmo_id_remap_reserve(nmo_id_remap_t *remap, size_t count) {
    if (!remap) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid remap table");
    }
    if (count > SIZE_MAX / sizeof(nmo_id_remap_entry_t)) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Remap table size overflow");
    }
    if (count > remap->capacity) {
        nmo_id_remap_entry_t *entries = (nmo_id_remap_entry_t *)nmo_arena_grow(
            remap->arena, remap->entries, sizeof(nmo_id_remap_entry_t) * remap->capacity,
            sizeof(nmo_id_remap_entry_t) * remap->count, sizeof(nmo_id_remap_entry_t) * count, 8);
        if (!entries) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Out of memory");
        }
        remap->entries = entries;
        remap->capacity = count;
    }
    if (count > remap->lookup_capacity) {
        nmo_object_id_t *lookup = (nmo_object_id_t *)nmo_arena_grow(
            remap->arena, remap->lookup, remap->lookup_capacity * sizeof(nmo_object_id_t),
            remap->lookup_capacity * sizeof(nmo_object_id_t), count * sizeof(nmo_object_id_t),
            _Alignof(nmo_object_id_t));
        if (!lookup) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Out of memory");
        }
        memset(lookup + remap->lookup_capacity, 0,
               (count - remap->lookup_capacity) * sizeof(nmo_object_id_t));
        remap->lookup = lookup;
        remap->lookup_capacity = count;
    }
    NMO_RETURN_OK();
}

void nmo_id_remap_destroy(nmo_id_remap_t *remap) {
    // Memory is managed by arena, nothing to do
    (void) remap;
}

nmo_status_t nmo_id_remap_add(nmo_id_remap_t *remap, nmo_object_id_t old_id, nmo_object_id_t new_id) {
    if (!remap) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid remap table");
    }

    // Check if we need to expand
    if (remap->count >= remap->capacity) {
        size_t new_capacity = remap->capacity * 2;
        nmo_id_remap_entry_t *new_entries = (nmo_id_remap_entry_t *) nmo_arena_grow(
            remap->arena, remap->entries, sizeof(nmo_id_remap_entry_t) * remap->capacity,
            sizeof(nmo_id_remap_entry_t) * remap->count,
            sizeof(nmo_id_remap_entry_t) * new_capacity, 8);
        if (!new_entries) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Out of memory");
        }
        remap->entries = new_entries;
        remap->capacity = new_capacity;
    }

    // Add new entry
    remap->entries[remap->count].old_id = old_id;
    remap->entries[remap->count].new_id = new_id;
    remap->count++;

    // Store the one-based entry index so every target, including UINT32_MAX, is representable.
    size_t slot = (size_t)old_id;
    if (slot >= remap->lookup_capacity) {
        size_t new_cap = slot + 256;
        if (new_cap < remap->lookup_capacity * 2)
            new_cap = remap->lookup_capacity * 2;
        nmo_object_id_t *new_lookup = (nmo_object_id_t *)nmo_arena_grow(
            remap->arena, remap->lookup, remap->lookup_capacity * sizeof(nmo_object_id_t),
            remap->lookup_capacity * sizeof(nmo_object_id_t),
            new_cap * sizeof(nmo_object_id_t), _Alignof(nmo_object_id_t));
        if (new_lookup != NULL) {
            memset(new_lookup + remap->lookup_capacity, 0,
                   (new_cap - remap->lookup_capacity) * sizeof(nmo_object_id_t));
            remap->lookup = new_lookup;
            remap->lookup_capacity = new_cap;
        }
    }
    if (remap->lookup != NULL && slot < remap->lookup_capacity && remap->count <= UINT32_MAX) {
        remap->lookup[slot] = (uint32_t)remap->count;
    } else {
        /* The direct index could not be grown or represented. */
        remap->needs_scan = 1;
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_id_remap_lookup_id(const nmo_id_remap_t *remap, nmo_object_id_t old_id, nmo_object_id_t *out_new_id) {
    if (!remap || !out_new_id) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }

    /* Zero denotes an unmapped slot. */
    size_t slot = (size_t)old_id;
    if (remap->lookup != NULL && slot < remap->lookup_capacity) {
        nmo_object_id_t stored = remap->lookup[slot];
        if (stored != 0) {
            *out_new_id = remap->entries[stored - 1u].new_id;
            NMO_RETURN_OK();
        }
    }

    /* A miss in the direct table is final unless some entry is not in it. */
    if (!remap->needs_scan) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_WARNING, "ID not found in remap table");
    }
    for (size_t i = 0; i < remap->count; i++) {
        if (remap->entries[i].old_id == old_id) {
            *out_new_id = remap->entries[i].new_id;
            NMO_RETURN_OK();
        }
    }

    NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_WARNING, "ID not found in remap table");
}

size_t nmo_id_remap_get_count(const nmo_id_remap_t *remap) {
    return remap ? remap->count : 0;
}

bool nmo_id_remap_is_identity(const nmo_id_remap_t *remap) {
    if (remap == NULL) return true;
    for (size_t i = 0; i < remap->count; ++i) {
        if (remap->entries[i].old_id != remap->entries[i].new_id) return false;
    }
    return true;
}

nmo_status_t nmo_id_remap_mark_missing_indices(nmo_id_remap_t *remap, uint32_t original_count) {
    if (remap == NULL) return NMO_ERR_INVALID_ARGUMENT;
    for (uint32_t i = 0; i < original_count; ++i) {
        nmo_object_id_t target;
        if (nmo_id_remap_lookup_id(remap, i, &target) != NMO_OK) {
            NMO_RETURN_IF_ERROR(nmo_id_remap_add(remap, i, NMO_OBJECT_ID_INVALID));
        }
    }
    return NMO_OK;
}

void nmo_id_remap_clear(nmo_id_remap_t *remap) {
    if (remap) {
        remap->count = 0;
        remap->needs_scan = 0;
        if (remap->lookup != NULL && remap->lookup_capacity > 0) {
            memset(remap->lookup, 0, remap->lookup_capacity * sizeof(nmo_object_id_t));
        }
    }
}
