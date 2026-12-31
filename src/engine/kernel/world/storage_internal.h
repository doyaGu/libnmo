/**
 * @file kernel/world/storage_internal.h
 * @brief Internal storage representation and helpers shared between storage.c and storage_query.c.
 */

#ifndef ENG_KERNEL_WORLD_STORAGE_INTERNAL_H
#define ENG_KERNEL_WORLD_STORAGE_INTERNAL_H

#include "world.h"

#include "core/nmo_arena.h"
#include "format/nmo_object.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"

#include <stdlib.h>
#include <string.h>

#define WS_PAGE_BITS    12u
#define WS_PAGE_SIZE    (1u << WS_PAGE_BITS)
#define WS_NO_COMPONENT 0xFFFFFFFFu
/* An index slot's segment once its object is removed */
#define WS_REMOVED      UINT32_MAX

typedef struct ws_table ws_table_t;

typedef struct ws_detached {
    struct ws_detached *next;
    void *data;
} ws_detached_t;

typedef struct ws_record {
    const char *name; /* the world's own (owns_name), else a loaded document's */
    uint32_t flags;
    uint32_t registration; /* CKObjectManager slot, independent of the document ID window */
    bool owns_name;
    nmo_arena_t *state_arena;
    ws_detached_t *detached;
} ws_record_t;

typedef struct ws_window {
    nmo_object_id_t first, last;
} ws_window_t;

typedef struct ws_segment {
    ws_table_t *table;
    ws_window_t window;
    bool stateless; /* loaded rows of a class leaving states: no state column */
    bool loaded;    /* loaded document window; runtime segments compact dead rows */
    uint32_t count, held_count, capacity;
    uint64_t *live;       /* one bit per row */
    nmo_object_id_t *ids; /* rising */
    ws_record_t *records;
    void **columns; /* table->column_count bases */
} ws_segment_t;

/* A table's segment list entry, by window start then stateless flag */
typedef struct ws_segment_entry {
    nmo_object_id_t first;
    bool stateless;
    uint32_t segment; /* storage segment index */
} ws_segment_entry_t;

struct ws_table {
    nmo_class_id_t class_id;
    uint32_t column_count, column_capacity;
    uint32_t *strides;
    uint32_t *aligns;
    nmo_component_id_t *column_component; /* WS_NO_COMPONENT for the state */
    const uint16_t *layer_column_of;      /* points into world->rows; NULL if no layers */
    uint32_t layer_limit;
    uint16_t *registered_column_of; /* registered component index -> column */
    uint32_t registered_limit;
    bool leaves_state; /* a class whose loaded rows keep no state */
    ws_segment_entry_t *segments;
    uint32_t segment_count, segment_capacity;
};

/* The storage's table list entry, by class */
typedef struct ws_table_entry {
    nmo_class_id_t class_id;
    ws_table_t *table;
} ws_table_entry_t;

/* An index of fixed-size entries by object ID, in pages made on first use */
typedef struct ws_pages {
    void **pages;
    uint16_t *counts;
    uint16_t *removed;
    uint32_t count;
} ws_pages_t;

typedef struct ws_slot {
    uint32_t segment; /* storage segment index + 1; 0 never used; WS_REMOVED */
    uint32_t row;
} ws_slot_t;

typedef struct ws_component {
    nmo_component_kind_t kind;
    uint32_t size, align, stride;
    nmo_class_id_t *classes;
    size_t class_count;
    nmo_component_hooks_t hooks;
    /* Sparse: entry index + 1 by ID, entries packed `stride` bytes apart */
    ws_pages_t index;
    uint8_t *data;
    nmo_object_id_t *owners;
    uint32_t count, capacity;
} ws_component_t;

typedef struct ws_name_node {
    struct ws_name_node *next;
    uint32_t hash;
    nmo_object_id_t id;
} ws_name_node_t;

typedef struct ws_name_bucket {
    ws_name_node_t *head, *tail;
} ws_name_bucket_t;

typedef struct ws_storage {
    nmo_object_id_t next_id;
    ws_window_t *windows;
    uint32_t window_count, window_capacity;
    ws_table_entry_t *tables;
    uint32_t table_count, table_capacity;
    ws_segment_t **segments;
    uint32_t segment_count, segment_capacity;
    ws_pages_t index; /* ws_slot_t by ID */
    ws_name_bucket_t *name_buckets;
    uint32_t name_bucket_count;
    uint32_t name_entry_count;
    ws_name_node_t *free_name_nodes;
    ws_component_t *components; /* ID: NMO_WORLD_REGISTERED_COMPONENT_BIT | index */
    uint32_t component_count, column_component_count;
    uint32_t object_count;
    uint32_t registration_count;
    uint32_t *free_registrations;
    uint32_t free_count, free_capacity;
    uint32_t layout_version; /* incremented when any segment's rows move */
    uint32_t hook_depth;     /* hooks running: structure is refused */
    nmo_arena_t *arena;      /* loaded states' allocations; made by the first load */
    uint64_t *stateless;     /* bitset of classes whose loaded rows keep no state */
    uint32_t stateless_words;
} ws_storage_t;

typedef enum ws_hook {
    WS_HOOK_ADD,
    WS_HOOK_REMOVE,
} ws_hook_t;

/* ---- inline helpers ---- */

static inline ws_storage_t *storage_of(const nmo_world_t *world)
{
    return (ws_storage_t *)world->impl;
}

static inline void *ws_alloc(const nmo_world_t *world, size_t bytes, size_t align)
{
    void *p = bytes != 0 ? nmo_alloc(world->allocator, bytes, align) : NULL;
    if (p != NULL) memset(p, 0, bytes);
    return p;
}

static inline void ws_free(const nmo_world_t *world, void *p)
{
    if (p != NULL) nmo_free(world->allocator, p);
}

static inline char *ws_strdup(const nmo_world_t *world, const char *text)
{
    if (text == NULL) return NULL;
    size_t n = strlen(text) + 1;
    char *copy = nmo_alloc(world->allocator, n, 1);
    if (copy != NULL) memcpy(copy, text, n);
    return copy;
}

/* Free a record's name if it is the world's own */
static inline void drop_name(const nmo_world_t *world, ws_record_t *record)
{
    if (record->owns_name) ws_free(world, (char *)record->name);
    record->name = NULL;
    record->owns_name = false;
}

static inline uint32_t ws_hash_name(const char *name)
{
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)name; *p != 0; p++) {
        h ^= *p;
        h *= 16777619u;
    }
    return h;
}

/* In `count` items `stride` bytes apart, each starting with a rising uint32_t key: the first
   whose key is not below `key` */
static inline uint32_t first_at_least(const void *items, size_t stride, uint32_t count,
                                      uint32_t key)
{
    uint32_t low = 0, high = count;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2u;
        uint32_t at;
        memcpy(&at, (const uint8_t *)items + (size_t)mid * stride, sizeof(at));
        if (at < key) low = mid + 1u;
        else high = mid;
    }
    return low;
}

static inline bool bit_get(const uint64_t *bits, uint32_t i)
{
    return (bits[i >> 6] >> (i & 63u)) & 1u;
}

static inline void bit_set(uint64_t *bits, uint32_t i, bool on)
{
    if (on) bits[i >> 6] |= (uint64_t)1 << (i & 63u);
    else bits[i >> 6] &= ~((uint64_t)1 << (i & 63u));
}

static inline uint32_t lowest_bit(uint64_t word)
{
#if defined(__GNUC__) || defined(__clang__)
    return (uint32_t)__builtin_ctzll(word);
#else
    uint32_t i = 0;
    while (!(word & 1u)) {
        i++;
        word >>= 1;
    }
    return i;
#endif
}

/* The first bit in [from, limit) that is set in `bits` xor `flip`, a word at a time; else
   `limit` */
static inline uint32_t scan_bits(const uint64_t *bits, uint32_t from, uint32_t limit, uint64_t flip)
{
    while (from < limit) {
        uint64_t word = (bits[from >> 6] ^ flip) >> (from & 63u);
        if (word != 0) {
            uint32_t at = from + lowest_bit(word);
            return at < limit ? at : limit;
        }
        from = (from | 63u) + 1u;
    }
    return limit;
}

static inline uint32_t first_live_row(const ws_segment_t *segment, uint32_t from, uint32_t limit)
{
    return scan_bits(segment->live, from, limit, 0u);
}

static inline uint32_t first_dead_row(const ws_segment_t *segment, uint32_t from, uint32_t limit)
{
    return scan_bits(segment->live, from, limit, ~(uint64_t)0);
}

/* Entry `id` of `size`-byte entries, NULL when its page was never made */
static inline void *page_entry(const ws_pages_t *index, size_t size, nmo_object_id_t id)
{
    uint32_t page = id >> WS_PAGE_BITS;
    if (page >= index->count || index->pages[page] == NULL) return NULL;
    return (uint8_t *)index->pages[page] + (size_t)(id & (WS_PAGE_SIZE - 1u)) * size;
}

static inline ws_segment_t *segment_of(const ws_storage_t *st, const ws_slot_t *slot)
{
    return st->segments[slot->segment - 1u];
}

/* The slot of an object the storage holds, hidden or not; NULL for none */
static inline ws_slot_t *slot_held(const ws_storage_t *st, nmo_object_id_t id)
{
    ws_slot_t *slot = page_entry(&st->index, sizeof(ws_slot_t), id);
    return slot != NULL && slot->segment != 0 && slot->segment != WS_REMOVED ? slot : NULL;
}

/* The slot of a live object, one the reads and walks see (its row's live bit set: a hidden
   object's is clear), NULL for none */
static inline ws_slot_t *slot_of(const ws_storage_t *st, nmo_object_id_t id)
{
    ws_slot_t *slot = slot_held(st, id);
    return slot != NULL && bit_get(segment_of(st, slot)->live, slot->row) ? slot : NULL;
}

static inline const ws_window_t *window_of(const ws_storage_t *st, nmo_object_id_t id)
{
    if (id == UINT32_MAX) return NULL; /* reserve never hands it out */
    uint32_t after = first_at_least(st->windows, sizeof(*st->windows), st->window_count, id + 1u);
    if (after == 0) return NULL;
    const ws_window_t *window = &st->windows[after - 1u];
    return id <= window->last ? window : NULL;
}

static inline ws_table_t *table_of_class(const ws_storage_t *st, nmo_class_id_t class_id)
{
    uint32_t at = first_at_least(st->tables, sizeof(*st->tables), st->table_count, class_id);
    return at < st->table_count && st->tables[at].class_id == class_id ? st->tables[at].table
                                                                        : NULL;
}

/* Whether the segment has column `c`: a stateless one has no state (WS_NO_COMPONENT) */
static inline bool has_column(const ws_segment_t *segment, uint32_t c)
{
    return segment->table->column_component[c] != WS_NO_COMPONENT || !segment->stateless;
}

static inline uint32_t row_of_id(const ws_segment_t *segment, nmo_object_id_t id)
{
    return first_at_least(segment->ids, sizeof(*segment->ids), segment->count, id);
}

/* The first row whose ID is above `id` */
static inline uint32_t row_after_id(const ws_segment_t *segment, nmo_object_id_t id)
{
    return id == UINT32_MAX ? segment->count : row_of_id(segment, id + 1u);
}

static inline void *cell(const ws_segment_t *segment, uint32_t column, uint32_t row)
{
    return (uint8_t *)segment->columns[column] + (size_t)row * segment->table->strides[column];
}

static inline nmo_world_row_t row_at(const ws_segment_t *segment, uint32_t row)
{
    const ws_table_t *table = segment->table;
    return (nmo_world_row_t){
        .columns = (const void *const *)segment->columns,
        .strides = table->strides,
        .layer_column_of = segment->stateless ? NULL : table->layer_column_of,
        .registered_column_of = table->registered_column_of,
        .layer_limit = segment->stateless ? 0u : table->layer_limit,
        .registered_limit = table->registered_limit,
        .row = row,
        .class_id = table->class_id,
    };
}

static inline ws_component_t *component_of(const ws_storage_t *st, nmo_component_id_t c)
{
    if ((c & NMO_WORLD_REGISTERED_COMPONENT_BIT) == 0u) return NULL;
    uint32_t index = c & ~NMO_WORLD_REGISTERED_COMPONENT_BIT;
    return index < st->component_count ? &st->components[index] : NULL;
}

static inline uint32_t *sparse_entry(const ws_component_t *component, nmo_object_id_t id)
{
    uint32_t *entry = page_entry(&component->index, sizeof(uint32_t), id);
    return entry != NULL && *entry != 0 ? entry : NULL;
}

static inline void *sparse_data(const ws_component_t *component, uint32_t entry)
{
    return component->data + (size_t)(entry - 1u) * component->stride;
}

static inline ws_record_t *record_of(const ws_storage_t *st, nmo_object_id_t id)
{
    const ws_slot_t *slot = slot_of(st, id);
    return slot != NULL ? &segment_of(st, slot)->records[slot->row] : NULL;
}

/* ---- cross-TU helpers defined in storage.c ---- */

bool eng_ws_grow(const nmo_world_t *world, void *slot, size_t item_size, size_t align,
                 size_t old_count, size_t new_count);
bool eng_ws_name_reserve(const nmo_world_t *world, ws_storage_t *st, uint32_t additional);
ws_name_node_t *eng_ws_alloc_name_node(const nmo_world_t *world, ws_storage_t *st);
void eng_ws_free_name_node(ws_storage_t *st, ws_name_node_t *node);
void eng_ws_name_insert(ws_storage_t *st, ws_name_node_t *node, nmo_object_id_t id, uint32_t hash);
void eng_ws_name_remove(ws_storage_t *st, nmo_object_id_t id, const char *name);
ws_table_t *eng_ws_make_table(const nmo_world_t *world, ws_storage_t *st, nmo_class_id_t class_id);
uint32_t eng_ws_segment_index_for(const nmo_world_t *world, ws_storage_t *st, ws_table_t *table,
                                  const ws_window_t *window, bool loaded, bool *made);
bool eng_ws_resize_rows(const nmo_world_t *world, ws_segment_t *segment, uint32_t capacity);
nmo_status_t eng_ws_add_row(nmo_world_t *world, nmo_object_id_t id, nmo_class_id_t class_id,
                            const char *name, bool borrowed, bool loaded);
void eng_ws_release_state(const nmo_world_t *world, ws_segment_t *segment, uint32_t row);
nmo_status_t eng_ws_ensure_arena(const nmo_world_t *world, ws_storage_t *st);

#endif /* ENG_KERNEL_WORLD_STORAGE_INTERNAL_H */
