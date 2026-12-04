/**
 * @file save_id_remap.c
 * @brief Save-time runtime ID to file ID remap planning.
 */

#include "nmo_serializer.h"

#include "format/nmo_id_remap.h"
#include "format/nmo_object.h"
#include "core/nmo_arena.h"

#include <stdalign.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef struct nmo_save_id_remap_plan {
    nmo_id_remap_t *remap;
    nmo_arena_t *arena;
    size_t objects_remapped;
    int owns_arena;
} nmo_save_id_remap_plan_t;

typedef struct used_id_set {
    nmo_arena_t *arena;
    uint64_t *dense_bits;
    uint32_t dense_limit;
    uint32_t *sparse_slots;
    size_t sparse_capacity;
    size_t sparse_count;
} used_id_set_t;

static uint32_t hash_u32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static bool used_id_set_init(used_id_set_t *set, nmo_arena_t *arena, size_t object_count)
{
    memset(set, 0, sizeof(*set));
    set->arena = arena;

    /* Cover dense file IDs [1, dense_limit) in an L1-friendly bitset; any sparse
       preserved/pinned IDs fall through to an open-addressing hash set. */
    size_t want_bits = 256u;
    if (object_count > 0 && object_count < ((size_t)1u << 19)) {
        size_t scaled = object_count * 2u + 64u;
        if (scaled > want_bits) {
            want_bits = scaled;
        }
    } else if (object_count >= ((size_t)1u << 19)) {
        want_bits = (size_t)1u << 20;
    }
    want_bits = (want_bits + 63u) & ~(size_t)63u;
    size_t word_count = want_bits >> 6;

    uint64_t *bits = (uint64_t *)nmo_arena_alloc(
        arena, word_count * sizeof(uint64_t), alignof(uint64_t));
    if (bits == NULL) {
        return false;
    }
    memset(bits, 0, word_count * sizeof(uint64_t));

    set->dense_bits = bits;
    set->dense_limit = (uint32_t)want_bits;
    return true;
}

static bool used_id_set_grow_sparse(used_id_set_t *set, size_t min_capacity)
{
    size_t new_cap = set->sparse_capacity != 0 ? set->sparse_capacity * 2u : 64u;
    while (new_cap < min_capacity) {
        if (new_cap > (SIZE_MAX >> 1) / sizeof(uint32_t)) {
            return false;
        }
        new_cap <<= 1;
    }

    uint32_t *new_slots = (uint32_t *)nmo_arena_alloc(
        set->arena, new_cap * sizeof(uint32_t), alignof(uint32_t));
    if (new_slots == NULL) {
        return false;
    }
    memset(new_slots, 0, new_cap * sizeof(uint32_t));

    size_t mask = new_cap - 1u;
    for (size_t i = 0; i < set->sparse_capacity; i++) {
        uint32_t id = set->sparse_slots[i];
        if (id == 0) {
            continue;
        }
        size_t slot = (size_t)hash_u32(id) & mask;
        while (new_slots[slot] != 0) {
            slot = (slot + 1u) & mask;
        }
        new_slots[slot] = id;
    }

    set->sparse_slots = new_slots;
    set->sparse_capacity = new_cap;
    return true;
}

static bool used_id_set_contains(const used_id_set_t *set, uint32_t id)
{
    if (id == 0) {
        return false;
    }
    if (id < set->dense_limit) {
        return (set->dense_bits[id >> 6] & (1ull << (id & 63u))) != 0;
    }
    if (set->sparse_slots == NULL || set->sparse_capacity == 0) {
        return false;
    }
    size_t mask = set->sparse_capacity - 1u;
    size_t slot = (size_t)hash_u32(id) & mask;
    for (;;) {
        uint32_t cur = set->sparse_slots[slot];
        if (cur == 0) {
            return false;
        }
        if (cur == id) {
            return true;
        }
        slot = (slot + 1u) & mask;
    }
}

/* Returns 1 if inserted, 0 if already present, -1 on allocation failure. */
static int used_id_set_insert(used_id_set_t *set, uint32_t id)
{
    if (id == 0) {
        return 0;
    }
    if (id < set->dense_limit) {
        uint64_t mask = 1ull << (id & 63u);
        uint64_t *word = &set->dense_bits[id >> 6];
        if ((*word & mask) != 0) {
            return 0;
        }
        *word |= mask;
        return 1;
    }
    if (set->sparse_capacity == 0 || (set->sparse_count + 1u) * 2u > set->sparse_capacity) {
        if (!used_id_set_grow_sparse(set, (set->sparse_count + 1u) * 2u)) {
            return -1;
        }
    }
    size_t mask = set->sparse_capacity - 1u;
    size_t slot = (size_t)hash_u32(id) & mask;
    for (;;) {
        uint32_t cur = set->sparse_slots[slot];
        if (cur == 0) {
            set->sparse_slots[slot] = id;
            set->sparse_count++;
            return 1;
        }
        if (cur == id) {
            return 0;
        }
        slot = (slot + 1u) & mask;
    }
}

nmo_save_id_remap_plan_t *nmo_save_id_remap_plan_create_fixed(const nmo_object_repository_t *repo,
                                                              nmo_object_t **objects_to_save,
                                                              size_t object_count,
                                                              const nmo_id_remap_t *fixed)
{
    if (repo == NULL || objects_to_save == NULL || object_count == 0) {
        return NULL;
    }
    (void)repo;

    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    if (arena == NULL) {
        return NULL;
    }

    nmo_save_id_remap_plan_t *plan = (nmo_save_id_remap_plan_t *)nmo_arena_alloc(
        arena, sizeof(nmo_save_id_remap_plan_t), alignof(nmo_save_id_remap_plan_t));
    if (plan == NULL) {
        nmo_arena_destroy(arena);
        return NULL;
    }

    plan->arena = arena;
    plan->objects_remapped = 0;
    plan->owns_arena = 1;

    plan->remap = nmo_id_remap_create(arena);
    if (plan->remap == NULL) {
        nmo_arena_destroy(arena);
        return NULL;
    }

    used_id_set_t used_set;
    if (!used_id_set_init(&used_set, arena, object_count)) {
        nmo_arena_destroy(arena);
        return NULL;
    }

    for (size_t i = 0; i < object_count; i++) {
        nmo_object_t *obj = objects_to_save[i];
        if (obj == NULL) {
            continue;
        }

        uint32_t pinned = 0;
        bool has_pin = fixed && nmo_id_remap_lookup_id(fixed, obj->id, &pinned) == NMO_OK;
        if (has_pin && (!pinned || pinned == NMO_OBJECT_ID_INVALID ||
                        (obj->file_id && obj->file_id != pinned))) {
            nmo_arena_destroy(arena);
            return NULL;
        }
        uint32_t identity = has_pin ? pinned : obj->file_id;
        if (identity != 0) {
            if (used_id_set_insert(&used_set, identity) <= 0) {
                nmo_arena_destroy(arena);
                return NULL;
            }
        }
    }

    nmo_object_id_t next_file_id = 1;

    for (size_t i = 0; i < object_count; i++) {
        nmo_object_t *obj = objects_to_save[i];
        if (obj == NULL) {
            continue;
        }

        nmo_object_id_t runtime_id = obj->id;
        nmo_object_id_t file_id = obj->file_id;
        bool pinned = fixed && nmo_id_remap_lookup_id(fixed, runtime_id, &file_id) == NMO_OK;

        if (obj->file_id == 0 && !pinned) {
            while (used_id_set_contains(&used_set, next_file_id)) {
                next_file_id++;
            }
            file_id = next_file_id;
            if (used_id_set_insert(&used_set, file_id) < 0) {
                nmo_arena_destroy(arena);
                return NULL;
            }
            next_file_id++;
        }

        nmo_status_t result = nmo_id_remap_add(plan->remap, runtime_id, file_id);
        if (result != NMO_OK) {
            nmo_arena_destroy(arena);
            return NULL;
        }
        plan->objects_remapped++;
    }

    return plan;
}

nmo_save_id_remap_plan_t *nmo_save_id_remap_plan_create(const nmo_object_repository_t *repo,
                                                        nmo_object_t **objects, size_t count)
{
    return nmo_save_id_remap_plan_create_fixed(repo, objects, count, NULL);
}

nmo_id_remap_t *nmo_save_id_remap_plan_get_table(const nmo_save_id_remap_plan_t *plan)
{
    return plan ? plan->remap : NULL;
}

size_t nmo_save_id_remap_plan_get_remapped_count(const nmo_save_id_remap_plan_t *plan)
{
    return plan ? plan->objects_remapped : 0;
}

void nmo_save_id_remap_plan_destroy(nmo_save_id_remap_plan_t *plan)
{
    if (plan != NULL && plan->owns_arena) {
        nmo_arena_destroy(plan->arena);
    }
}
