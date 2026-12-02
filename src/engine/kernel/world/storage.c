/**
 * @file kernel/world/storage.c
 * @brief The world's own storage: one table per class, the class's objects in
 *        one segment per ID window with rows in ID order, an index from ID to
 *        row, and sparse components by ID.
 *
 * Everything lives in the world's allocator, so a world on a region's
 * allocator is checkpointed with the region. Tables and segments are allocated
 * one by one: adding a table or segment never moves another's rows. A removed
 * object leaves a dead row and a removed mark in the index behind; its ID is
 * never used again, and rows are never swapped or compacted.
 *
 * While a component hook runs, the world refuses to add or remove objects or
 * sparse components, so the rows a hook's caller holds stay where they are.
 *
 * A loaded object's state is a copy of its document's (nmo_object_state_copy)
 * whose allocations are in the storage's arena: they go with the world, not
 * with the object.
 */

#include "world.h"

#include "core/nmo_arena.h"
#include "format/nmo_object.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"

#include <stdlib.h>
#include <string.h>

#define WS_PAGE_BITS 12u
#define WS_PAGE_SIZE (1u << WS_PAGE_BITS)
#define WS_NO_COMPONENT 0xFFFFFFFFu
/* An index slot's segment once its object is removed */
#define WS_REMOVED UINT32_MAX

typedef struct ws_table ws_table_t;

typedef struct ws_detached {
    struct ws_detached *next;
    void *data;
} ws_detached_t;

typedef struct ws_record {
    const char *name; /* the world's own (owns_name), else a loaded document's */
    uint32_t flags;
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
    bool stateless;               /* loaded rows of a class leaving states: no state column */
    bool loaded;                  /* loaded document window; runtime segments compact dead rows */
    uint32_t count, held_count, capacity;
    uint64_t *live;               /* one bit per row */
    nmo_object_id_t *ids;         /* rising */
    ws_record_t *records;
    void **columns;               /* table->column_count bases */
} ws_segment_t;

/* A table's segment list entry, by window start then stateless flag */
typedef struct ws_segment_entry {
    nmo_object_id_t first;
    bool stateless;
    uint32_t segment;             /* storage segment index */
} ws_segment_entry_t;

struct ws_table {
    nmo_class_id_t class_id;
    uint32_t column_count, column_capacity;
    uint32_t *strides;
    uint32_t *aligns;
    nmo_component_id_t *column_component; /* WS_NO_COMPONENT for the state */
    const uint16_t *layer_column_of;      /* points into world->rows; NULL if no layers */
    uint32_t layer_limit;
    uint16_t *registered_column_of;       /* registered component index -> column */
    uint32_t registered_limit;
    bool leaves_state;            /* a class whose loaded rows keep no state */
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
    uint32_t segment;             /* storage segment index + 1; 0 never used; WS_REMOVED */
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
    ws_pages_t index;             /* ws_slot_t by ID */
    ws_name_bucket_t *name_buckets;
    uint32_t name_bucket_count;
    uint32_t name_entry_count;
    ws_name_node_t *free_name_nodes;
    ws_component_t *components;   /* ID: NMO_WORLD_REGISTERED_COMPONENT_BIT | index */
    uint32_t component_count, column_component_count;
    uint32_t object_count;
    uint32_t layout_version;      /* incremented when any segment's rows move */
    uint32_t hook_depth;          /* hooks running: structure is refused */
    nmo_arena_t *arena;           /* loaded states' allocations; made by the first load */
    uint64_t *stateless;          /* bitset of classes whose loaded rows keep no state */
    uint32_t stateless_words;
} ws_storage_t;

typedef enum ws_hook {
    WS_HOOK_ADD,
    WS_HOOK_REMOVE,
} ws_hook_t;

/* ---- memory ---- */

static ws_storage_t *storage_of(const nmo_world_t *world)
{
    return (ws_storage_t *)world->impl;
}

static void *ws_alloc(const nmo_world_t *world, size_t bytes, size_t align)
{
    void *p = bytes != 0 ? nmo_alloc(world->allocator, bytes, align) : NULL;
    if (p != NULL) memset(p, 0, bytes);
    return p;
}

static void ws_free(const nmo_world_t *world, void *p)
{
    if (p != NULL) nmo_free(world->allocator, p);
}

/* Grow the array whose pointer is at `slot` (any object pointer) from `old_count` to
   `new_count` items, zeroing the new part; false, with the array kept, out of memory. The
   pointer is read and written by memcpy, so `slot` needs no cast. */
static bool ws_grow(const nmo_world_t *world, void *slot, size_t item_size, size_t align,
                    size_t old_count, size_t new_count)
{
    if (new_count > SIZE_MAX / item_size) return false;
    void *items;
    memcpy(&items, slot, sizeof(items));
    void *grown = ws_alloc(world, item_size * new_count, align);
    if (grown == NULL) return false;
    if (items != NULL && old_count != 0) memcpy(grown, items, item_size * old_count);
    ws_free(world, items);
    memcpy(slot, &grown, sizeof(grown));
    return true;
}

/* Room for one more of `count` items in the array at `slot`, doubling `*capacity` (from
   `first`) when it is full; false out of memory */
static bool ws_room(const nmo_world_t *world, void *slot, size_t item_size, size_t align,
                    uint32_t count, uint32_t *capacity, uint32_t first)
{
    if (count < *capacity) return true;
    uint32_t grown = *capacity != 0 ? *capacity * 2u : first;
    if (grown <= *capacity || !ws_grow(world, slot, item_size, align, count, grown)) return false;
    *capacity = grown;
    return true;
}

static char *ws_strdup(const nmo_world_t *world, const char *text)
{
    if (text == NULL) return NULL;
    size_t n = strlen(text) + 1;
    char *copy = nmo_alloc(world->allocator, n, 1);
    if (copy != NULL) memcpy(copy, text, n);
    return copy;
}

/* Free a record's name if it is the world's own */
static void drop_name(const nmo_world_t *world, ws_record_t *record)
{
    if (record->owns_name) ws_free(world, (char *)record->name);
    record->name = NULL;
    record->owns_name = false;
}

static uint32_t ws_hash_name(const char *name)
{
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)name; *p != 0; p++) {
        h ^= *p;
        h *= 16777619u;
    }
    return h;
}

static ws_name_node_t *ws_alloc_name_node(const nmo_world_t *world, ws_storage_t *st)
{
    if (st->free_name_nodes != NULL) {
        ws_name_node_t *node = st->free_name_nodes;
        st->free_name_nodes = node->next;
        *node = (ws_name_node_t){0};
        return node;
    }
    return ws_alloc(world, sizeof(ws_name_node_t), _Alignof(ws_name_node_t));
}

static void ws_free_name_node(ws_storage_t *st, ws_name_node_t *node)
{
    if (node == NULL) return;
    node->next = st->free_name_nodes;
    st->free_name_nodes = node;
}

static bool ws_name_reserve(const nmo_world_t *world, ws_storage_t *st, uint32_t additional)
{
    if (additional == 0) return true;
    if (additional > UINT32_MAX - st->name_entry_count) return false;
    uint32_t total = st->name_entry_count + additional;
    uint32_t cap = st->name_bucket_count;
    if (cap != 0 && total <= cap - (cap >> 2)) return true;
    uint32_t new_cap = cap != 0 ? cap : 64u;
    while (total > new_cap - (new_cap >> 2)) {
        if (new_cap > UINT32_MAX / 2u) return false;
        new_cap *= 2u;
    }
    ws_name_bucket_t *buckets = ws_alloc(world, sizeof(*buckets) * new_cap, _Alignof(ws_name_bucket_t));
    if (buckets == NULL) return false;
    uint32_t mask = new_cap - 1u;
    for (uint32_t b = 0; b < st->name_bucket_count; b++) {
        ws_name_node_t *node = st->name_buckets[b].head;
        while (node != NULL) {
            ws_name_node_t *next = node->next;
            node->next = NULL;
            ws_name_bucket_t *dst = &buckets[node->hash & mask];
            if (dst->tail != NULL) dst->tail->next = node;
            else dst->head = node;
            dst->tail = node;
            node = next;
        }
    }
    ws_free(world, st->name_buckets);
    st->name_buckets = buckets;
    st->name_bucket_count = new_cap;
    return true;
}

static void ws_name_insert(ws_storage_t *st, ws_name_node_t *node, nmo_object_id_t id, uint32_t hash)
{
    ws_name_bucket_t *bucket = &st->name_buckets[hash & (st->name_bucket_count - 1u)];
    node->id = id;
    node->hash = hash;
    node->next = NULL;
    if (bucket->tail == NULL) {
        bucket->head = bucket->tail = node;
        st->name_entry_count++;
        return;
    }
    if (id > bucket->tail->id) {
        bucket->tail->next = node;
        bucket->tail = node;
        st->name_entry_count++;
        return;
    }
    ws_name_node_t *prev = NULL, *cur = bucket->head;
    while (cur != NULL && cur->id < id) {
        prev = cur;
        cur = cur->next;
    }
    if (cur != NULL && cur->id == id) {
        cur->hash = hash;
        ws_free_name_node(st, node);
        return;
    }
    node->next = cur;
    if (prev != NULL) prev->next = node;
    else bucket->head = node;
    if (cur == NULL) bucket->tail = node;
    st->name_entry_count++;
}

static void ws_name_remove(ws_storage_t *st, nmo_object_id_t id, const char *name)
{
    if (name == NULL || st->name_bucket_count == 0) return;
    uint32_t hash = ws_hash_name(name);
    ws_name_bucket_t *bucket = &st->name_buckets[hash & (st->name_bucket_count - 1u)];
    ws_name_node_t *prev = NULL, *cur = bucket->head;
    while (cur != NULL && cur->id < id) {
        prev = cur;
        cur = cur->next;
    }
    if (cur == NULL || cur->id != id) return;
    if (prev != NULL) prev->next = cur->next;
    else bucket->head = cur->next;
    if (bucket->tail == cur) bucket->tail = prev;
    st->name_entry_count--;
    ws_free_name_node(st, cur);
}

static uint32_t align_of(uint32_t align)
{
    return align != 0 ? align : (uint32_t)_Alignof(max_align_t);
}

static uint32_t stride_of(uint32_t size, uint32_t align)
{
    return (size + align - 1u) / align * align;
}

/* In `count` items `stride` bytes apart, each starting with a rising uint32_t key: the first
   whose key is not below `key` */
static uint32_t first_at_least(const void *items, size_t stride, uint32_t count, uint32_t key)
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

/* ---- live bits ---- */

static bool bit_get(const uint64_t *bits, uint32_t i)
{
    return (bits[i >> 6] >> (i & 63u)) & 1u;
}

static void bit_set(uint64_t *bits, uint32_t i, bool on)
{
    if (on) bits[i >> 6] |= (uint64_t)1 << (i & 63u);
    else bits[i >> 6] &= ~((uint64_t)1 << (i & 63u));
}

static uint32_t lowest_bit(uint64_t word)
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
static uint32_t scan_bits(const uint64_t *bits, uint32_t from, uint32_t limit, uint64_t flip)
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

static uint32_t first_live_row(const ws_segment_t *segment, uint32_t from, uint32_t limit)
{
    return scan_bits(segment->live, from, limit, 0u);
}

static uint32_t first_dead_row(const ws_segment_t *segment, uint32_t from, uint32_t limit)
{
    return scan_bits(segment->live, from, limit, ~(uint64_t)0);
}

/* ---- paged indexes ---- */

/* Entry `id` of `size`-byte entries, NULL when its page was never made */
static void *page_entry(const ws_pages_t *index, size_t size, nmo_object_id_t id)
{
    uint32_t page = id >> WS_PAGE_BITS;
    if (page >= index->count || index->pages[page] == NULL) return NULL;
    return (uint8_t *)index->pages[page] + (size_t)(id & (WS_PAGE_SIZE - 1u)) * size;
}

static uint16_t page_capacity_of(uint32_t page)
{
    return (uint16_t)(page == 0 ? WS_PAGE_SIZE - 1u : WS_PAGE_SIZE);
}

static bool page_is_all_removed(const ws_pages_t *index, nmo_object_id_t id)
{
    uint32_t page = id >> WS_PAGE_BITS;
    return page < index->count && index->removed != NULL && index->pages[page] == NULL &&
           index->counts[page] == 0 && index->removed[page] >= page_capacity_of(page);
}

/* The same entry, its page made (zeroed) when missing; NULL out of memory */
static void *page_make(const nmo_world_t *world, ws_pages_t *index, size_t size, size_t align,
                       nmo_object_id_t id, bool track_removed)
{
    uint32_t page = id >> WS_PAGE_BITS;
    if (page >= index->count) {
        if (!ws_grow(world, &index->pages, sizeof(void *), _Alignof(void *), index->count,
                     (size_t)page + 1u) ||
            !ws_grow(world, &index->counts, sizeof(*index->counts), _Alignof(uint16_t),
                     index->count, (size_t)page + 1u) ||
            (track_removed &&
             !ws_grow(world, &index->removed, sizeof(*index->removed), _Alignof(uint16_t),
                      index->count, (size_t)page + 1u))) {
            return NULL;
        }
        index->count = page + 1u;
    }
    if (index->pages[page] == NULL) {
        index->pages[page] = ws_alloc(world, size * WS_PAGE_SIZE, align);
        if (index->pages[page] == NULL) return NULL;
    }
    return page_entry(index, size, id);
}

static void free_pages(const nmo_world_t *world, ws_pages_t *index)
{
    for (uint32_t p = 0; p < index->count; p++) ws_free(world, index->pages[p]);
    ws_free(world, index->pages);
    ws_free(world, index->counts);
    ws_free(world, index->removed);
}

/* The slot of an object the storage holds, hidden or not; NULL for none */
static ws_slot_t *slot_held(const ws_storage_t *st, nmo_object_id_t id)
{
    ws_slot_t *slot = page_entry(&st->index, sizeof(ws_slot_t), id);
    return slot != NULL && slot->segment != 0 && slot->segment != WS_REMOVED ? slot : NULL;
}

static ws_segment_t *segment_of(const ws_storage_t *st, const ws_slot_t *slot);

/* The slot of a live object, one the reads and walks see (its row's live bit set: a hidden
   object's is clear), NULL for none */
static ws_slot_t *slot_of(const ws_storage_t *st, nmo_object_id_t id)
{
    ws_slot_t *slot = slot_held(st, id);
    return slot != NULL && bit_get(segment_of(st, slot)->live, slot->row) ? slot : NULL;
}

static ws_segment_t *segment_of(const ws_storage_t *st, const ws_slot_t *slot)
{
    return st->segments[slot->segment - 1u];
}

static const ws_window_t *window_of(const ws_storage_t *st, nmo_object_id_t id)
{
    if (id == UINT32_MAX) return NULL; /* reserve never hands it out */
    uint32_t after = first_at_least(st->windows, sizeof(*st->windows), st->window_count, id + 1u);
    if (after == 0) return NULL;
    const ws_window_t *window = &st->windows[after - 1u];
    return id <= window->last ? window : NULL;
}

/* ---- tables and segments ---- */

static ws_table_t *table_of_class(const ws_storage_t *st, nmo_class_id_t class_id)
{
    uint32_t at = first_at_least(st->tables, sizeof(*st->tables), st->table_count, class_id);
    return at < st->table_count && st->tables[at].class_id == class_id ? st->tables[at].table
                                                                        : NULL;
}

static bool is_stateless_class(const ws_storage_t *st, nmo_class_id_t class_id)
{
    uint32_t word = class_id / 64u;
    return word < st->stateless_words && ((st->stateless[word] >> (class_id % 64u)) & 1ull) != 0;
}

static bool add_column(const nmo_world_t *world, ws_table_t *table, uint32_t size, uint32_t align,
                       nmo_component_id_t c)
{
    if (table->column_count >= NMO_WORLD_NO_COLUMN) return false;
    if (table->column_count == table->column_capacity) {
        uint32_t old_cap = table->column_capacity;
        uint32_t new_cap = old_cap != 0 ? old_cap * 2u : 8u;
        if (!ws_grow(world, &table->strides, sizeof(*table->strides), _Alignof(uint32_t), old_cap,
                     new_cap) ||
            !ws_grow(world, &table->aligns, sizeof(*table->aligns), _Alignof(uint32_t), old_cap,
                     new_cap) ||
            !ws_grow(world, &table->column_component, sizeof(*table->column_component),
                     _Alignof(nmo_component_id_t), old_cap, new_cap)) {
            return false;
        }
        table->column_capacity = new_cap;
    }
    uint32_t column = table->column_count++;
    table->strides[column] = stride_of(size, align);
    table->aligns[column] = align;
    table->column_component[column] = c;
    return true;
}

static void free_table_fields(const nmo_world_t *world, ws_table_t *table)
{
    if (table == NULL) return;
    ws_free(world, table->strides);
    ws_free(world, table->aligns);
    ws_free(world, table->column_component);
    ws_free(world, table->registered_column_of);
    ws_free(world, table->segments);
    ws_free(world, table);
}

/* A new, empty table for the class, in the storage's list; NULL out of memory. */
static ws_table_t *make_table(const nmo_world_t *world, ws_storage_t *st, nmo_class_id_t class_id)
{
    ws_table_t *table = ws_alloc(world, sizeof(*table), _Alignof(ws_table_t));
    if (table == NULL) return NULL;
    table->class_id = class_id;
    if (st->component_count != 0) {
        table->registered_column_of = ws_alloc(
            world, sizeof(*table->registered_column_of) * st->component_count, _Alignof(uint16_t));
        if (table->registered_column_of == NULL) {
            free_table_fields(world, table);
            return NULL;
        }
        table->registered_limit = st->component_count;
        for (uint32_t i = 0; i < table->registered_limit; i++) {
            table->registered_column_of[i] = NMO_WORLD_NO_COLUMN;
        }
    }
    /* The class's state struct, its own type's or its nearest registered ancestor's: column 0,
       every layer the class has. A class with no layer (a chunk-only object) has no state. */
    const nmo_type_descriptor_t *type =
        class_id < world->class_limit && world->row_of[class_id] != 0
            ? nmo_type_registry_find_by_class_id_inherited(world->types, class_id) : NULL;
    if (type != NULL && type->size != 0) {
        if (!add_column(world, table, type->size, align_of(type->alignment), WS_NO_COMPONENT)) {
            free_table_fields(world, table);
            return NULL;
        }
        table->layer_column_of = nmo_world_class_columns(world, class_id);
        table->layer_limit = table->layer_column_of != NULL ? world->class_limit : 0u;
        table->leaves_state = is_stateless_class(st, class_id);
    }
    for (uint32_t i = 0; i < st->component_count; i++) {
        const ws_component_t *component = &st->components[i];
        bool carries = false;
        for (size_t k = 0; k < component->class_count && !carries; k++) {
            carries = nmo_world_class_is_a(world, class_id, component->classes[k]);
        }
        if (carries) {
            nmo_component_id_t c = NMO_WORLD_REGISTERED_COMPONENT_BIT | i;
            if (!add_column(world, table, component->size, component->align, c)) {
                free_table_fields(world, table);
                return NULL;
            }
            table->registered_column_of[i] = (uint16_t)(table->column_count - 1u);
        }
    }
    if (!ws_room(world, &st->tables, sizeof(*st->tables), _Alignof(ws_table_entry_t),
                 st->table_count, &st->table_capacity, 16u)) {
        free_table_fields(world, table);
        return NULL;
    }
    uint32_t at = first_at_least(st->tables, sizeof(*st->tables), st->table_count, class_id);
    memmove(st->tables + at + 1u, st->tables + at, (st->table_count - at) * sizeof(*st->tables));
    st->tables[at] = (ws_table_entry_t){class_id, table};
    st->table_count++;
    return table;
}

/* Take a table make_table just made back out */
static void drop_table(const nmo_world_t *world, ws_storage_t *st, ws_table_t *table)
{
    uint32_t at = first_at_least(st->tables, sizeof(*st->tables), st->table_count, table->class_id);
    st->table_count--;
    memmove(st->tables + at, st->tables + at + 1u, (st->table_count - at) * sizeof(*st->tables));
    free_table_fields(world, table);
}

/* The storage index of the table's segment for `(window, stateless)`, made (*made set) when
   missing; UINT32_MAX out of memory. Sibling (!stateless, stateless) segments share a window. */
static uint32_t segment_index_for(const nmo_world_t *world, ws_storage_t *st, ws_table_t *table,
                                  const ws_window_t *window, bool loaded, bool *made)
{
    const size_t entry = sizeof(*table->segments);
    const bool stateless = loaded && table->leaves_state;
    uint32_t at = first_at_least(table->segments, entry, table->segment_count, window->first);
    while (at < table->segment_count && table->segments[at].first == window->first) {
        if (table->segments[at].stateless == stateless) {
            return table->segments[at].segment;
        }
        if (!stateless && table->segments[at].stateless) break;
        at++;
    }
    ws_segment_t *segment = ws_alloc(world, sizeof(*segment), _Alignof(ws_segment_t));
    void **columns = table->column_count != 0
                         ? ws_alloc(world, sizeof(*columns) * table->column_count, _Alignof(void *))
                         : NULL;
    if (segment == NULL || (table->column_count != 0 && columns == NULL) ||
        !ws_room(world, &table->segments, entry, _Alignof(ws_segment_entry_t),
                 table->segment_count, &table->segment_capacity, 4u) ||
        !ws_room(world, &st->segments, sizeof(*st->segments), _Alignof(ws_segment_t *),
                 st->segment_count, &st->segment_capacity, 16u)) {
        ws_free(world, columns);
        ws_free(world, segment);
        return UINT32_MAX;
    }
    segment->table = table;
    segment->window = *window;
    segment->stateless = stateless;
    segment->loaded = loaded;
    segment->columns = columns;
    uint32_t index = st->segment_count++;
    st->segments[index] = segment;
    memmove(table->segments + at + 1u, table->segments + at, (table->segment_count - at) * entry);
    table->segments[at] = (ws_segment_entry_t){window->first, stateless, index};
    table->segment_count++;
    *made = true;
    return index;
}

static void drop_row_allocs(const nmo_world_t *world, ws_record_t *record)
{
    while (record->detached != NULL) {
        ws_detached_t *node = record->detached;
        record->detached = node->next;
        ws_free(world, node->data);
        ws_free(world, node);
    }
    if (record->state_arena != NULL) {
        nmo_arena_destroy(record->state_arena);
        record->state_arena = NULL;
    }
}

static void free_segment(const nmo_world_t *world, ws_segment_t *segment)
{
    for (uint32_t row = 0; row < segment->count; row++) {
        drop_name(world, &segment->records[row]);
        drop_row_allocs(world, &segment->records[row]);
    }
    if (segment->columns != NULL) {
        for (uint32_t c = 0; c < segment->table->column_count; c++) ws_free(world, segment->columns[c]);
        ws_free(world, segment->columns);
    }
    ws_free(world, segment->ids);
    ws_free(world, segment->records);
    ws_free(world, segment->live);
    ws_free(world, segment);
}

/* Take a segment segment_index_for just made (the storage's last) back out */
static void drop_segment(const nmo_world_t *world, ws_storage_t *st, uint32_t index)
{
    ws_segment_t *segment = st->segments[index];
    ws_table_t *table = segment->table;
    const size_t entry = sizeof(*table->segments);
    uint32_t at = first_at_least(table->segments, entry, table->segment_count,
                                 segment->window.first);
    while (at < table->segment_count && table->segments[at].segment != index) at++;
    table->segment_count--;
    memmove(table->segments + at, table->segments + at + 1u, (table->segment_count - at) * entry);
    st->segment_count--;
    free_segment(world, segment);
}

/* Whether the segment has column `c`: a stateless one has no state (WS_NO_COMPONENT) */
static bool has_column(const ws_segment_t *segment, uint32_t c)
{
    return segment->table->column_component[c] != WS_NO_COMPONENT || !segment->stateless;
}

/* Room for `capacity` rows, at least the segment's count; every column, the IDs, records and
   live bits move */
static bool resize_rows(const nmo_world_t *world, ws_segment_t *segment, uint32_t capacity)
{
    const ws_table_t *table = segment->table;
    void **columns =
        table->column_count != 0 ? calloc(table->column_count, sizeof(*columns)) : NULL;
    nmo_object_id_t *ids = ws_alloc(world, sizeof(*ids) * capacity, _Alignof(nmo_object_id_t));
    ws_record_t *records = ws_alloc(world, sizeof(*records) * capacity, _Alignof(ws_record_t));
    size_t words = (capacity + 63u) / 64u;
    uint64_t *live = ws_alloc(world, sizeof(*live) * words, _Alignof(uint64_t));
    bool ok = (table->column_count == 0 || columns != NULL) && ids != NULL && records != NULL &&
              live != NULL;
    for (uint32_t c = 0; ok && c < table->column_count; c++) {
        if (!has_column(segment, c)) continue;
        columns[c] = ws_alloc(world, (size_t)table->strides[c] * capacity, table->aligns[c]);
        ok = columns[c] != NULL;
    }
    if (!ok) {
        ws_free(world, ids);
        ws_free(world, records);
        ws_free(world, live);
        if (columns != NULL) {
            for (uint32_t c = 0; c < table->column_count; c++) ws_free(world, columns[c]);
            free(columns);
        }
        return false;
    }
    if (segment->count != 0) {
        memcpy(ids, segment->ids, sizeof(*ids) * segment->count);
        memcpy(records, segment->records, sizeof(*records) * segment->count);
        memcpy(live, segment->live, sizeof(*live) * ((segment->count + 63u) / 64u));
        for (uint32_t c = 0; c < table->column_count; c++) {
            if (!has_column(segment, c)) continue;
            memcpy(columns[c], segment->columns[c], (size_t)table->strides[c] * segment->count);
        }
    }
    ws_free(world, segment->ids);
    ws_free(world, segment->records);
    ws_free(world, segment->live);
    for (uint32_t c = 0; c < table->column_count; c++) {
        ws_free(world, segment->columns[c]);
        segment->columns[c] = columns[c];
    }
    free(columns);
    segment->ids = ids;
    segment->records = records;
    segment->live = live;
    segment->capacity = capacity;
    if (segment->count != 0) storage_of(world)->layout_version++;
    return true;
}

/* Room for `needed` rows, doubling the capacity */
static bool reserve_rows(const nmo_world_t *world, ws_segment_t *segment, uint32_t needed)
{
    if (needed <= segment->capacity) return true;
    uint32_t capacity = segment->capacity ? segment->capacity : 8u;
    while (capacity < needed) {
        if (capacity > UINT32_MAX / 2u) return false;
        capacity *= 2u;
    }
    return resize_rows(world, segment, capacity);
}

static uint32_t row_of_id(const ws_segment_t *segment, nmo_object_id_t id)
{
    return first_at_least(segment->ids, sizeof(*segment->ids), segment->count, id);
}

/* The first row whose ID is above `id` */
static uint32_t row_after_id(const ws_segment_t *segment, nmo_object_id_t id)
{
    return id == UINT32_MAX ? segment->count : row_of_id(segment, id + 1u);
}

static void *cell(const ws_segment_t *segment, uint32_t column, uint32_t row)
{
    return (uint8_t *)segment->columns[column] + (size_t)row * segment->table->strides[column];
}

static nmo_world_row_t row_at(const ws_segment_t *segment, uint32_t row)
{
    const ws_table_t *table = segment->table;
    return (nmo_world_row_t){
        .columns = segment->columns,
        .strides = table->strides,
        .layer_column_of = segment->stateless ? NULL : table->layer_column_of,
        .registered_column_of = table->registered_column_of,
        .layer_limit = segment->stateless ? 0u : table->layer_limit,
        .registered_limit = table->registered_limit,
        .row = row,
        .class_id = table->class_id,
    };
}

/* Open row `at`, moving the rows from it up by one and their live objects' slots with them */
static void open_row(ws_storage_t *st, ws_segment_t *segment, uint32_t at)
{
    const ws_table_t *table = segment->table;
    uint32_t moved = segment->count - at;
    if (moved != 0) {
        memmove(segment->ids + at + 1u, segment->ids + at, sizeof(*segment->ids) * moved);
        memmove(segment->records + at + 1u, segment->records + at,
                sizeof(*segment->records) * moved);
        for (uint32_t c = 0; c < table->column_count; c++) {
            if (!has_column(segment, c)) continue;
            memmove(cell(segment, c, at + 1u), cell(segment, c, at),
                    (size_t)table->strides[c] * moved);
        }
        for (uint32_t row = segment->count; row > at; row--) {
            bit_set(segment->live, row, bit_get(segment->live, row - 1u));
            ws_slot_t *slot = slot_held(st, segment->ids[row]);
            if (slot != NULL) slot->row = row;
        }
        st->layout_version++;
    }
    segment->count++;
}

/* ---- components ---- */

static ws_component_t *component_of(const ws_storage_t *st, nmo_component_id_t c)
{
    if ((c & NMO_WORLD_REGISTERED_COMPONENT_BIT) == 0u) return NULL;
    uint32_t index = c & ~NMO_WORLD_REGISTERED_COMPONENT_BIT;
    return index < st->component_count ? &st->components[index] : NULL;
}

/* Run one of the component's hooks with the world's structure locked */
static void run_hook(nmo_world_t *world, ws_storage_t *st, const ws_component_t *component,
                     ws_hook_t which, nmo_object_id_t id, void *data)
{
    void (*hook)(void *, nmo_world_t *, nmo_object_id_t, void *) =
        which == WS_HOOK_ADD ? component->hooks.add : component->hooks.remove;
    if (hook == NULL) return;
    st->hook_depth++;
    hook(component->hooks.user, world, id, data);
    st->hook_depth--;
}

static void run_column_hooks(nmo_world_t *world, ws_storage_t *st, const ws_segment_t *segment,
                             uint32_t row, ws_hook_t which)
{
    const ws_table_t *table = segment->table;
    for (uint32_t column = 0; column < table->column_count; column++) {
        const ws_component_t *component = component_of(st, table->column_component[column]);
        if (component != NULL) {
            run_hook(world, st, component, which, segment->ids[row], cell(segment, column, row));
        }
    }
}

static uint32_t *sparse_entry(const ws_component_t *component, nmo_object_id_t id)
{
    uint32_t *entry = page_entry(&component->index, sizeof(uint32_t), id);
    return entry != NULL && *entry != 0 ? entry : NULL;
}

static void *sparse_data(const ws_component_t *component, uint32_t entry)
{
    return component->data + (size_t)(entry - 1u) * component->stride;
}

nmo_status_t nmo_world_storage_register_component(nmo_world_t *world,
                                                  const nmo_component_desc_t *desc,
                                                  nmo_component_id_t *out)
{
    ws_storage_t *st = storage_of(world);
    if (st->table_count != 0 || st->hook_depth != 0) return NMO_ERR_INVALID_STATE;
    bool column = desc->kind == NMO_COMPONENT_COLUMN;
    if ((!column && desc->kind != NMO_COMPONENT_SPARSE) || desc->size == 0 ||
        (desc->align & (desc->align - 1u)) != 0 ||
        (column && (desc->classes == NULL || desc->class_count == 0))) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (st->component_count >= NMO_WORLD_REGISTERED_COMPONENT_BIT ||
        (column && st->column_component_count >= NMO_WORLD_NO_COLUMN - 1u)) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }
    nmo_class_id_t *classes = NULL;
    if (column) {
        classes = ws_alloc(world, sizeof(*classes) * desc->class_count, _Alignof(nmo_class_id_t));
        if (classes == NULL) return NMO_ERR_NOMEM;
        memcpy(classes, desc->classes, sizeof(*classes) * desc->class_count);
    }
    if (!ws_grow(world, &st->components, sizeof(*st->components), _Alignof(ws_component_t),
                 st->component_count, st->component_count + 1u)) {
        ws_free(world, classes);
        return NMO_ERR_NOMEM;
    }
    uint32_t align = align_of(desc->align);
    st->components[st->component_count] = (ws_component_t){
        .kind = desc->kind, .size = desc->size, .align = align,
        .stride = stride_of(desc->size, align), .classes = classes,
        .class_count = column ? desc->class_count : 0, .hooks = desc->hooks,
    };
    st->column_component_count += column;
    *out = NMO_WORLD_REGISTERED_COMPONENT_BIT | st->component_count++;
    return NMO_OK;
}

void *nmo_world_storage_sparse_ensure(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    ws_storage_t *st = storage_of(world);
    ws_component_t *component = component_of(st, c);
    if (component == NULL || component->kind != NMO_COMPONENT_SPARSE || slot_of(st, id) == NULL) {
        return NULL;
    }
    const uint32_t *existing = sparse_entry(component, id);
    if (existing != NULL) return sparse_data(component, *existing);
    if (st->hook_depth != 0) return NULL;
    uint32_t *entry =
        page_make(world, &component->index, sizeof(uint32_t), _Alignof(uint32_t), id, false);
    if (entry == NULL) return NULL;
    if (component->count == component->capacity) {
        uint32_t capacity = component->capacity;
        if (!ws_room(world, &component->owners, sizeof(*component->owners),
                     _Alignof(nmo_object_id_t), component->count, &capacity, 8u) ||
            !ws_grow(world, &component->data, component->stride, component->align,
                     component->count, capacity)) {
            return NULL;
        }
        component->capacity = capacity;
    }
    *entry = ++component->count;
    component->index.counts[id >> WS_PAGE_BITS]++;
    component->owners[*entry - 1u] = id;
    void *data = sparse_data(component, *entry);
    memset(data, 0, component->stride);
    run_hook(world, st, component, WS_HOOK_ADD, id, data);
    return data;
}

/* Take the object's entry: its remove hook, then the last entry moves into its place */
static void sparse_take(nmo_world_t *world, ws_storage_t *st, ws_component_t *component,
                        uint32_t *entry, nmo_object_id_t id)
{
    uint32_t at = *entry;
    run_hook(world, st, component, WS_HOOK_REMOVE, id, sparse_data(component, at));
    uint32_t last = component->count;
    if (at != last) {
        memcpy(sparse_data(component, at), sparse_data(component, last), component->stride);
        nmo_object_id_t moved = component->owners[last - 1u];
        component->owners[at - 1u] = moved;
        *sparse_entry(component, moved) = at;
    }
    *entry = 0;
    component->count--;
    uint32_t page = id >> WS_PAGE_BITS;
    if (--component->index.counts[page] == 0) {
        ws_free(world, component->index.pages[page]);
        component->index.pages[page] = NULL;
    }
}

nmo_status_t nmo_world_storage_sparse_remove(nmo_world_t *world, nmo_object_id_t id,
                                             nmo_component_id_t c)
{
    ws_storage_t *st = storage_of(world);
    ws_component_t *component = component_of(st, c);
    if (component == NULL || component->kind != NMO_COMPONENT_SPARSE) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (st->hook_depth != 0) return NMO_ERR_INVALID_STATE;
    uint32_t *entry = sparse_entry(component, id);
    if (entry == NULL) return NMO_ERR_NOT_FOUND;
    sparse_take(world, st, component, entry, id);
    return NMO_OK;
}

/* ---- objects ---- */

nmo_status_t nmo_world_storage_reserve(nmo_world_t *world, nmo_object_id_t count,
                                       nmo_object_id_t *out_first)
{
    ws_storage_t *st = storage_of(world);
    if (count > UINT32_MAX - st->next_id) return NMO_ERR_LIMIT_EXCEEDED;
    if (!ws_room(world, &st->windows, sizeof(*st->windows), _Alignof(ws_window_t),
                 st->window_count, &st->window_capacity, 8u)) {
        return NMO_ERR_NOMEM;
    }
    st->windows[st->window_count++] = (ws_window_t){st->next_id, st->next_id + count - 1u};
    *out_first = st->next_id;
    st->next_id += count;
    return NMO_OK;
}

/* Add object `id` named `name`, which the world copies, or with `borrowed` keeps: a name of a
   loaded document, which outlives the row */
static nmo_status_t add_row(nmo_world_t *world, nmo_object_id_t id, nmo_class_id_t class_id,
                            const char *name, bool borrowed, bool loaded)
{
    ws_storage_t *st = storage_of(world);
    if (st->hook_depth != 0) return NMO_ERR_INVALID_STATE;
    const ws_window_t *window = window_of(st, id);
    if (window == NULL) return NMO_ERR_OUT_OF_BOUNDS;
    if (page_is_all_removed(&st->index, id)) return NMO_ERR_ALREADY_EXISTS;
    const ws_slot_t *used = page_entry(&st->index, sizeof(ws_slot_t), id);
    if (used != NULL && used->segment != 0) return NMO_ERR_ALREADY_EXISTS; /* live or removed */
    /* Everything that can fail first; a failure takes back what it made */
    ws_slot_t *slot = page_make(world, &st->index, sizeof(ws_slot_t), _Alignof(ws_slot_t), id, true);
    char *copy = borrowed ? NULL : ws_strdup(world, name);
    ws_name_node_t *name_node = NULL;
    if (name != NULL) {
        if (!ws_name_reserve(world, st, 1u) ||
            (name_node = ws_alloc_name_node(world, st)) == NULL) {
            ws_free(world, copy);
            return NMO_ERR_NOMEM;
        }
    }
    if (slot == NULL || (!borrowed && name != NULL && copy == NULL)) {
        ws_free_name_node(st, name_node);
        ws_free(world, copy);
        return NMO_ERR_NOMEM;
    }
    ws_table_t *table = table_of_class(st, class_id);
    bool made_table = table == NULL, made_segment = false;
    if (made_table && (table = make_table(world, st, class_id)) == NULL) {
        ws_free_name_node(st, name_node);
        ws_free(world, copy);
        return NMO_ERR_NOMEM;
    }
    uint32_t segment_at = segment_index_for(world, st, table, window, loaded, &made_segment);
    ws_segment_t *segment = segment_at != UINT32_MAX ? st->segments[segment_at] : NULL;
    if (segment == NULL || !reserve_rows(world, segment, segment->count + 1u)) {
        if (made_segment) drop_segment(world, st, segment_at);
        if (made_table) drop_table(world, st, table);
        ws_free_name_node(st, name_node);
        ws_free(world, copy);
        return NMO_ERR_NOMEM;
    }
    uint32_t row = row_of_id(segment, id);
    open_row(st, segment, row);
    segment->ids[row] = id;
    segment->records[row] = borrowed ? (ws_record_t){.name = name}
                                     : (ws_record_t){.name = copy, .owns_name = copy != NULL};
    if (name_node != NULL) ws_name_insert(st, name_node, id, ws_hash_name(name));
    bit_set(segment->live, row, true);
    for (uint32_t c = 0; c < table->column_count; c++) {
        if (has_column(segment, c)) memset(cell(segment, c, row), 0, table->strides[c]);
    }
    *slot = (ws_slot_t){segment_at + 1u, row};
    segment->held_count++;
    st->index.counts[id >> WS_PAGE_BITS]++;
    st->object_count++;
    run_column_hooks(world, st, segment, row, WS_HOOK_ADD);
    return NMO_OK;
}

nmo_status_t nmo_world_storage_add(nmo_world_t *world, nmo_object_id_t id,
                                   nmo_class_id_t class_id, const char *name)
{
    return add_row(world, id, class_id, name, false, false);
}

static void compact_segment(ws_storage_t *st, ws_segment_t *segment)
{
    const ws_table_t *table = segment->table;
    uint32_t dst = 0;
    bool moved = false;
    for (uint32_t src = 0; src < segment->count; src++) {
        ws_slot_t *slot = slot_held(st, segment->ids[src]);
        if (slot == NULL) continue;
        if (dst != src) {
            moved = true;
            segment->ids[dst] = segment->ids[src];
            segment->records[dst] = segment->records[src];
            bit_set(segment->live, dst, bit_get(segment->live, src));
            for (uint32_t c = 0; c < table->column_count; c++) {
                if (!has_column(segment, c)) continue;
                memcpy(cell(segment, c, dst), cell(segment, c, src), table->strides[c]);
            }
            slot->row = dst;
        }
        dst++;
    }
    segment->count = dst;
    if (moved) st->layout_version++;
}

static void reclaim_segment(const nmo_world_t *world, ws_storage_t *st, ws_segment_t *segment)
{
    while (segment->count > 0 && slot_held(st, segment->ids[segment->count - 1u]) == NULL) {
        segment->count--;
    }
    if (segment->loaded) return;
    if (segment->count >= 16u && segment->held_count * 2u <= segment->count) {
        compact_segment(st, segment);
    }
    uint32_t target = 16u;
    uint32_t want = segment->count <= UINT32_MAX / 2u ? segment->count * 2u : UINT32_MAX;
    while (target < want && target <= UINT32_MAX / 2u) target *= 2u;
    if (target <= segment->capacity / 2u) {
        (void)resize_rows(world, segment, target);
    }
}

static void release_state(const nmo_world_t *world, ws_segment_t *segment, uint32_t row);

nmo_status_t nmo_world_storage_remove(nmo_world_t *world, nmo_object_id_t id)
{
    ws_storage_t *st = storage_of(world);
    if (st->hook_depth != 0) return NMO_ERR_INVALID_STATE;
    ws_slot_t *slot = slot_held(st, id);
    if (slot == NULL) return NMO_ERR_NOT_FOUND;
    ws_segment_t *segment = segment_of(st, slot);
    uint32_t row = slot->row;
    run_column_hooks(world, st, segment, row, WS_HOOK_REMOVE);
    release_state(world, segment, row);
    for (uint32_t i = 0; i < st->component_count; i++) {
        ws_component_t *component = &st->components[i];
        uint32_t *entry =
            component->kind == NMO_COMPONENT_SPARSE ? sparse_entry(component, id) : NULL;
        if (entry != NULL) sparse_take(world, st, component, entry, id);
    }
    if (segment->records[row].name != NULL) ws_name_remove(st, id, segment->records[row].name);
    drop_name(world, &segment->records[row]);
    segment->records[row] = (ws_record_t){0};
    bit_set(segment->live, row, false);
    *slot = (ws_slot_t){WS_REMOVED, 0};
    segment->held_count--;
    st->object_count--;
    uint32_t page = id >> WS_PAGE_BITS;
    st->index.counts[page]--;
    st->index.removed[page]++;
    if (st->index.counts[page] == 0 && st->index.removed[page] >= page_capacity_of(page)) {
        ws_free(world, st->index.pages[page]);
        st->index.pages[page] = NULL;
    }
    reclaim_segment(world, st, segment);
    return NMO_OK;
}

/* ---- loads ---- */

static ws_record_t *record_of(const ws_storage_t *st, nmo_object_id_t id)
{
    const ws_slot_t *slot = slot_of(st, id);
    return slot != NULL ? &segment_of(st, slot)->records[slot->row] : NULL;
}


/* The map a load without one uses: its range onto its window, any other ID to none */
typedef struct ws_window_map {
    nmo_object_id_t first, last, world_first;
} ws_window_map_t;

static nmo_object_id_t map_onto_window(void *user, nmo_object_id_t id)
{
    const ws_window_map_t *window = user;
    return id >= window->first && id <= window->last ? window->world_first + (id - window->first)
                                                     : 0u;
}

/* The arena states are copied into, as a document's: their resizable arrays come from the world's
   allocator, and release_state frees them */
static nmo_status_t ensure_arena(const nmo_world_t *world, ws_storage_t *st)
{
    if (st->arena == NULL) st->arena = nmo_object_state_arena_create(world->allocator, 64u * 1024u);
    return st->arena != NULL ? NMO_OK : NMO_ERR_NOMEM;
}

/* Free what a row's state holds outside the arena (its arrays), plus per-row detached CoW buffers
   and runtime state arena, before the state goes or is written over; state bytes are left zero */
static void release_state(const nmo_world_t *world, ws_segment_t *segment, uint32_t row)
{
    const ws_table_t *table = segment->table;
    if (table->column_count != 0 && table->column_component[0] == WS_NO_COMPONENT &&
        !segment->stateless) {
        void *state = cell(segment, 0, row);
        nmo_object_t view = {
            .class_id = table->class_id, .state = state, .state_size = table->strides[0],
        };
        nmo_object_state_release(world->types, &view);
        memset(state, 0, table->strides[0]);
    }
    drop_row_allocs(world, &segment->records[row]);
}

static nmo_status_t acquire_row_arena(const nmo_world_t *world, ws_storage_t *st,
                                      ws_segment_t *segment, uint32_t row, nmo_arena_t **out_arena)
{
    if (segment->loaded) {
        nmo_status_t status = ensure_arena(world, st);
        if (status == NMO_OK) *out_arena = st->arena;
        return status;
    }
    ws_record_t *record = &segment->records[row];
    if (record->state_arena == NULL) {
        record->state_arena = nmo_object_state_arena_create(world->allocator, 1024u);
        if (record->state_arena == NULL) return NMO_ERR_NOMEM;
    }
    *out_arena = record->state_arena;
    return NMO_OK;
}

static void trim_row_arena(ws_segment_t *segment, uint32_t row)
{
    ws_record_t *record = &segment->records[row];
    if (!segment->loaded && record->state_arena != NULL &&
        nmo_arena_bytes_used(record->state_arena) == 0) {
        nmo_arena_destroy(record->state_arena);
        record->state_arena = NULL;
    }
}

/* Copy a document object's state over object `id`'s, which it replaces */
static nmo_status_t copy_state(nmo_world_t *world, ws_storage_t *st, nmo_object_id_t id,
                               const nmo_object_t *object, nmo_object_id_map_fn map, void *user)
{
    const ws_slot_t *slot = slot_of(st, id);
    if (slot == NULL) return NMO_ERR_NOT_FOUND;
    ws_segment_t *segment = segment_of(st, slot);
    const ws_table_t *table = segment->table;
    bool has_state = table->column_count != 0 && table->column_component[0] == WS_NO_COMPONENT &&
                     !segment->stateless;
    if (!has_state || object->state == NULL) return NMO_OK;
    release_state(world, segment, slot->row);
    nmo_arena_t *arena = NULL;
    nmo_status_t status = acquire_row_arena(world, st, segment, slot->row, &arena);
    if (status != NMO_OK) return status;
    void *state = cell(segment, 0, slot->row);
    status = nmo_object_state_copy(world->types, object, arena, map, user,
                                   NMO_OBJECT_STATE_COPY_SHARE, state, table->strides[0]);
    trim_row_arena(segment, slot->row);
    return status;
}

/* A row's state copied into another row of its table. The storage keeps no type of its own for
   an object: a state copies as its class's type, as every object the engine loads or makes has
   one. A deep copy: sharing an array the original already copied into the arena would let a
   write to the copy reach the original. */
nmo_status_t nmo_world_storage_copy(nmo_world_t *world, nmo_object_id_t copy,
                                    nmo_object_id_t original, nmo_object_id_map_fn map, void *user)
{
    ws_storage_t *st = storage_of(world);
    if (st->hook_depth != 0) return NMO_ERR_INVALID_STATE;
    const ws_slot_t *from = slot_of(st, original), *to = slot_of(st, copy);
    if (from == NULL || to == NULL) return NMO_ERR_NOT_FOUND;
    const ws_segment_t *source = segment_of(st, from);
    ws_segment_t *target = segment_of(st, to);
    const ws_table_t *table = source->table;
    if (target->table != table) return NMO_ERR_INVALID_ARGUMENT;
    /* A loaded row that keeps no state leaves the copy the state its own load gave it */
    bool has_state = table->column_count != 0 && table->column_component[0] == WS_NO_COMPONENT &&
                     !source->stateless && !target->stateless;
    if (!has_state || copy == original) return NMO_OK;
    nmo_object_t view = {
        .id = original, .class_id = table->class_id,
        .state = cell(source, 0, from->row), .state_size = table->strides[0],
    };
    release_state(world, target, to->row);
    nmo_arena_t *arena = NULL;
    nmo_status_t status = acquire_row_arena(world, st, target, to->row, &arena);
    if (status != NMO_OK) return status;
    void *state = cell(target, 0, to->row);
    status = nmo_object_state_copy(world->types, &view, arena, map, user, 0, state,
                                   table->strides[0]);
    trim_row_arena(target, to->row);
    return status;
}

nmo_status_t nmo_world_storage_leave_states(nmo_world_t *world, const nmo_class_id_t *classes,
                                            size_t count)
{
    if (world == NULL || world->impl == NULL || (count != 0 && classes == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    ws_storage_t *st = storage_of(world);
    nmo_class_id_t max_cid = 0;
    for (size_t i = 0; i < count; i++) {
        if (classes[i] == 0) return NMO_ERR_INVALID_ARGUMENT;
        if (table_of_class(st, classes[i]) != NULL) return NMO_ERR_INVALID_STATE;
        if (classes[i] > max_cid) max_cid = classes[i];
    }
    if (count == 0) return NMO_OK;
    uint32_t need_words = (max_cid / 64u) + 1u;
    if (need_words > st->stateless_words) {
        if (!ws_grow(world, &st->stateless, sizeof(*st->stateless), _Alignof(uint64_t),
                     st->stateless_words, need_words)) {
            return NMO_ERR_NOMEM;
        }
        st->stateless_words = need_words;
    }
    for (size_t i = 0; i < count; i++) st->stateless[classes[i] / 64u] |= 1ull << (classes[i] % 64u);
    return NMO_OK;
}

nmo_status_t nmo_world_storage_copy_state(nmo_world_t *world, nmo_object_id_t id,
                                          const nmo_object_t *object, nmo_object_id_map_fn map,
                                          void *user)
{
    return copy_state(world, storage_of(world), id, object, map, user);
}

nmo_status_t nmo_world_storage_create_state(nmo_world_t *world, nmo_object_id_t id)
{
    ws_storage_t *st = storage_of(world);
    if (st->hook_depth != 0) return NMO_ERR_INVALID_STATE;
    const ws_slot_t *slot = slot_of(st, id);
    if (slot == NULL) return NMO_ERR_NOT_FOUND;
    ws_segment_t *segment = segment_of(st, slot);
    const ws_table_t *table = segment->table;
    if (table->column_count == 0 || table->column_component[0] != WS_NO_COMPONENT ||
        segment->stateless) {
        return NMO_OK;
    }
    release_state(world, segment, slot->row);
    nmo_arena_t *arena = NULL;
    nmo_status_t status = acquire_row_arena(world, st, segment, slot->row, &arena);
    if (status != NMO_OK) return status;
    status = nmo_object_state_create(world->types, table->class_id, arena,
                                     cell(segment, 0, slot->row), table->strides[0]);
    trim_row_arena(segment, slot->row);
    return status == NMO_ERR_NOT_FOUND ? NMO_OK : status;
}

/* Add one document object as `id`: its record, then its state copied into its row. A failure
   leaves no object behind. */
static nmo_status_t load_object(nmo_world_t *world, ws_storage_t *st, const nmo_object_t *object,
                                nmo_object_id_t id, nmo_object_id_map_fn map, void *user)
{
    nmo_status_t status = add_row(world, id, object->class_id, nmo_object_get_name(object), true, true);
    if (status != NMO_OK) return status;
    record_of(st, id)->flags = object->flags;
    status = copy_state(world, st, id, object, map, user);
    if (status != NMO_OK) (void)nmo_world_storage_remove(world, id);
    return status;
}

static int by_class_id(const void *a, const void *b)
{
    nmo_class_id_t x = *(const nmo_class_id_t *)a, y = *(const nmo_class_id_t *)b;
    return x < y ? -1 : x > y;
}

/* Room in the window's segment of each class for the objects a load adds, made at once: rows
   grown one doubling at a time leave every smaller copy behind in the world's allocator, and a
   region image keeps those holes. */
static nmo_status_t presize_load(nmo_world_t *world, ws_storage_t *st, nmo_object_id_t first,
                                 const nmo_object_t *const *objects, size_t count)
{
    const ws_window_t *window = window_of(st, first);
    if (window == NULL) return NMO_ERR_OUT_OF_BOUNDS;
    if (count == 0) return NMO_OK;
    nmo_class_id_t *class_ids = malloc(count * sizeof(*class_ids));
    if (class_ids == NULL) return NMO_ERR_NOMEM;
    uint32_t named = 0u;
    for (size_t i = 0; i < count; i++) {
        class_ids[i] = objects[i]->class_id;
        if (nmo_object_get_name(objects[i]) != NULL) named++;
    }
    if (named != 0u && !ws_name_reserve(world, st, named)) {
        free(class_ids);
        return NMO_ERR_NOMEM;
    }
    qsort(class_ids, count, sizeof(*class_ids), by_class_id);
    for (size_t i = 0; i < count;) {
        nmo_class_id_t class_id = class_ids[i];
        size_t run = i + 1u;
        while (run < count && class_ids[run] == class_id) run++;
        uint32_t qty = (uint32_t)(run - i);
        i = run;
        ws_table_t *table = table_of_class(st, class_id);
        if (table == NULL && (table = make_table(world, st, class_id)) == NULL) {
            free(class_ids);
            return NMO_ERR_NOMEM;
        }
        bool made = false;
        uint32_t at = segment_index_for(world, st, table, window, true, &made);
        if (at == UINT32_MAX) {
            free(class_ids);
            return NMO_ERR_NOMEM;
        }
        ws_segment_t *segment = st->segments[at];
        uint32_t needed = segment->count + qty;
        if (needed > segment->capacity && !resize_rows(world, segment, needed)) {
            free(class_ids);
            return NMO_ERR_NOMEM;
        }
    }
    free(class_ids);
    return NMO_OK;
}

static int by_object_id(const void *a, const void *b)
{
    nmo_object_id_t x = nmo_object_get_id(*(const nmo_object_t *const *)a);
    nmo_object_id_t y = nmo_object_get_id(*(const nmo_object_t *const *)b);
    return x < y ? -1 : x > y;
}

nmo_status_t nmo_world_storage_load(nmo_world_t *world, const nmo_world_load_desc_t *desc,
                                    nmo_object_id_t *out_first)
{
    ws_storage_t *st = storage_of(world);
    if (st->hook_depth != 0) return NMO_ERR_INVALID_STATE;
    nmo_object_id_t count = desc->last - desc->first + 1u;
    nmo_object_id_t first = desc->at;
    if (first != 0 && (count > UINT32_MAX - first || window_of(st, first) == NULL ||
                       window_of(st, first) != window_of(st, first + count - 1u))) {
        return NMO_ERR_OUT_OF_BOUNDS;
    }
    /* The range's objects in ID order, so their rows are appended */
    size_t total = nmo_object_repository_get_count(desc->repository), found = 0;
    const nmo_object_t **objects = total != 0 ? malloc(total * sizeof(*objects)) : NULL;
    if (total != 0 && objects == NULL) return NMO_ERR_NOMEM;
    for (size_t i = 0; i < total; i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(desc->repository, i);
        nmo_object_id_t id = object != NULL ? nmo_object_get_id(object) : 0u;
        if (id >= desc->first && id <= desc->last) objects[found++] = object;
    }
    if (found > 1) qsort(objects, found, sizeof(*objects), by_object_id);
    nmo_status_t status = first == 0 ? nmo_world_storage_reserve(world, count, &first) : NMO_OK;
    if (status == NMO_OK && found != 0) {
        status = presize_load(world, st, first, objects, found);
    }
    ws_window_map_t window = {desc->first, desc->last, first};
    nmo_object_id_map_fn map = desc->map != NULL ? desc->map : map_onto_window;
    void *user = desc->map != NULL ? desc->user : &window;
    size_t added = 0;
    while (status == NMO_OK && added < found) {
        const nmo_object_t *object = objects[added];
        nmo_object_id_t id = first + (nmo_object_get_id(object) - desc->first);
        status = load_object(world, st, object, id, map, user);
        if (status == NMO_OK) added++;
    }
    /* Take back what this load added, and only that */
    for (size_t k = 0; status != NMO_OK && k < added; k++) {
        (void)nmo_world_storage_remove(world, first + (nmo_object_get_id(objects[k]) - desc->first));
    }
    free(objects);
    if (status == NMO_OK) *out_first = first;
    return status;
}



/* A buffer a load left in its document is detached into the world's allocator before its first
   write and freed when the row releases or removes; one it cannot size is not handed out */
void *nmo_world_storage_buffer_mut(nmo_world_t *world, nmo_object_id_t id, void *slot,
                                   size_t bytes)
{
    ws_storage_t *st = storage_of(world);
    const ws_slot_t *row_slot = slot_of(st, id);
    if (row_slot == NULL) return NULL;
    ws_record_t *record = &segment_of(st, row_slot)->records[row_slot->row];
    void *data = NULL;
    memcpy(&data, slot, sizeof(data));
    if ((st->arena != NULL && nmo_arena_owns(st->arena, data)) ||
        (record->state_arena != NULL && nmo_arena_owns(record->state_arena, data))) {
        return data;
    }
    for (ws_detached_t *existing = record->detached; existing != NULL; existing = existing->next) {
        if (existing->data == data) return data;
    }
    if (bytes == 0) return NULL;
    void *copy = ws_alloc(world, bytes, _Alignof(max_align_t));
    ws_detached_t *node = ws_alloc(world, sizeof(*node), _Alignof(ws_detached_t));
    if (copy == NULL || node == NULL) {
        ws_free(world, copy);
        ws_free(world, node);
        return NULL;
    }
    memcpy(copy, data, bytes);
    node->data = copy;
    node->next = record->detached;
    record->detached = node;
    memcpy(slot, &copy, sizeof(copy));
    return copy;
}

/* ---- reads ---- */

bool nmo_world_storage_resolve(const nmo_world_t *world, nmo_object_id_t id, nmo_world_row_t *out)
{
    const ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_of(st, id);
    if (slot == NULL) return false;
    *out = row_at(segment_of(st, slot), slot->row);
    return true;
}

nmo_class_id_t nmo_world_storage_class_of(const nmo_world_t *world, nmo_object_id_t id)
{
    const ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_of(st, id);
    return slot != NULL ? segment_of(st, slot)->table->class_id : 0;
}

uint32_t nmo_world_storage_flags(const nmo_world_t *world, nmo_object_id_t id)
{
    const ws_record_t *record = record_of(storage_of(world), id);
    return record != NULL ? record->flags : 0u;
}

const char *nmo_world_storage_name(const nmo_world_t *world, nmo_object_id_t id)
{
    const ws_record_t *record = record_of(storage_of(world), id);
    return record != NULL ? record->name : NULL;
}

/* O(1) bucket probe + O(k) same-name candidates in ascending engine ID order */
nmo_object_id_t nmo_world_storage_named(const nmo_world_t *world, const char *name,
                                        nmo_class_id_t class_id, nmo_world_keep_fn keep, void *user)
{
    const ws_storage_t *st = storage_of(world);
    if (st->name_bucket_count == 0 || st->name_entry_count == 0) return 0u;
    uint32_t hash = ws_hash_name(name);
    for (const ws_name_node_t *node = st->name_buckets[hash & (st->name_bucket_count - 1u)].head;
         node != NULL; node = node->next) {
        if (node->hash != hash) continue;
        const ws_slot_t *slot = slot_of(st, node->id);
        if (slot == NULL) continue;
        const ws_segment_t *segment = segment_of(st, slot);
        const char *stored = segment->records[slot->row].name;
        if (stored == NULL || strcmp(stored, name) != 0) continue;
        if ((class_id == 0 || nmo_world_class_is_a(world, segment->table->class_id, class_id)) &&
            (keep == NULL || keep(user, node->id))) {
            return node->id;
        }
    }
    return 0u;
}

static void *storage_get_slot(const nmo_world_t *world, const ws_storage_t *st,
                              const ws_slot_t *slot, nmo_object_id_t id, nmo_component_id_t c)
{
    (void)world;
    const ws_component_t *component = component_of(st, c);
    if (component != NULL && component->kind == NMO_COMPONENT_SPARSE) {
        const uint32_t *entry = sparse_entry(component, id);
        return entry != NULL ? sparse_data(component, *entry) : NULL;
    }
    nmo_world_row_t row = row_at(segment_of(st, slot), slot->row);
    return nmo_world_row_get(&row, c);
}

void *nmo_world_storage_get(const nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    const ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_of(st, id);
    return slot != NULL ? storage_get_slot(world, st, slot, id, c) : NULL;
}

void *nmo_world_storage_get_held(const nmo_world_t *world, nmo_object_id_t id,
                                 nmo_component_id_t c)
{
    const ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_held(st, id);
    return slot != NULL ? storage_get_slot(world, st, slot, id, c) : NULL;
}

/* References hold world IDs */
nmo_object_id_t nmo_world_storage_ref(const nmo_world_t *world, nmo_object_id_t holder,
                                      const nmo_ref_t *ref)
{
    (void)holder;
    nmo_object_id_t id = ref->state == NMO_REF_RESOLVED ? ref->id : 0u;
    return id != 0 && slot_of(storage_of(world), id) != NULL ? id : 0u;
}

bool nmo_world_storage_ref_to(const nmo_world_t *world, nmo_object_id_t holder,
                              nmo_object_id_t target, nmo_ref_t *out)
{
    /* An object the engine hid can still be referenced */
    const ws_storage_t *st = storage_of(world);
    if (slot_held(st, holder) == NULL || (target != 0 && slot_held(st, target) == NULL)) {
        return false;
    }
    *out = nmo_ref_from_id(target);
    return true;
}

/* ---- writes ---- */

bool nmo_world_storage_hidden(const nmo_world_t *world, nmo_object_id_t id)
{
    const ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_held(st, id);
    return slot != NULL && !bit_get(segment_of(st, slot)->live, slot->row);
}

/* A hidden object keeps its ID, record, row and state, and goes out of the reads and walks (its
   row's live bit clear) until shown again */
nmo_status_t nmo_world_storage_set_hidden(nmo_world_t *world, nmo_object_id_t id, bool hidden)
{
    ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_held(st, id);
    if (slot == NULL) return NMO_ERR_NOT_FOUND;
    bit_set(segment_of(st, slot)->live, slot->row, !hidden);
    return NMO_OK;
}

/* Every object's arrays go in the storage's arena */
nmo_arena_t *nmo_world_storage_arena(nmo_world_t *world, nmo_object_id_t id)
{
    ws_storage_t *st = storage_of(world);
    return slot_of(st, id) != NULL && ensure_arena(world, st) == NMO_OK ? st->arena : NULL;
}

bool nmo_world_storage_reserve_name_buckets(nmo_world_t *world, uint32_t additional)
{
    return world != NULL && world->impl != NULL && ws_name_reserve(world, storage_of(world), additional);
}

bool nmo_world_storage_stage_name(nmo_world_t *world, nmo_object_id_t id, const char *name,
                                  nmo_world_staged_name_t *out)
{
    if (out == NULL) return false;
    *out = (nmo_world_staged_name_t){.id = id};
    if (world == NULL || world->impl == NULL) return false;
    ws_storage_t *st = storage_of(world);
    if (name == NULL) return true;
    char *copy = ws_strdup(world, name);
    ws_name_node_t *node = NULL;
    if (copy == NULL || !ws_name_reserve(world, st, 1u) ||
        (node = ws_alloc_name_node(world, st)) == NULL) {
        ws_free(world, copy);
        ws_free_name_node(st, node);
        return false;
    }
    out->copy = copy;
    out->node = node;
    return true;
}

void nmo_world_storage_commit_name(nmo_world_t *world, nmo_world_staged_name_t *staged)
{
    if (staged == NULL || staged->id == 0) return;
    ws_storage_t *st = storage_of(world);
    ws_record_t *record = record_of(st, staged->id);
    if (record == NULL) {
        ws_free(world, staged->copy);
        ws_free_name_node(st, (ws_name_node_t *)staged->node);
        *staged = (nmo_world_staged_name_t){0};
        return;
    }
    if (record->name != NULL) ws_name_remove(st, staged->id, record->name);
    drop_name(world, record);
    record->name = staged->copy;
    record->owns_name = staged->copy != NULL;
    if (staged->copy != NULL) {
        ws_name_insert(st, (ws_name_node_t *)staged->node, staged->id, ws_hash_name(staged->copy));
    } else {
        ws_free_name_node(st, (ws_name_node_t *)staged->node);
    }
    *staged = (nmo_world_staged_name_t){0};
}

void nmo_world_storage_abort_name(nmo_world_t *world, nmo_world_staged_name_t *staged)
{
    if (staged == NULL) return;
    if (world != NULL && world->impl != NULL) {
        ws_free(world, staged->copy);
        ws_free_name_node(storage_of(world), (ws_name_node_t *)staged->node);
    }
    *staged = (nmo_world_staged_name_t){0};
}

nmo_status_t nmo_world_storage_set_name(nmo_world_t *world, nmo_object_id_t id, const char *name)
{
    ws_storage_t *st = storage_of(world);
    ws_record_t *record = record_of(st, id);
    if (record == NULL) return NMO_ERR_NOT_FOUND;
    nmo_world_staged_name_t staged = {0};
    if (!nmo_world_storage_stage_name(world, id, name, &staged)) return NMO_ERR_NOMEM;
    nmo_world_storage_commit_name(world, &staged);
    return NMO_OK;
}

nmo_status_t nmo_world_storage_set_flags(nmo_world_t *world, nmo_object_id_t id, uint32_t flags)
{
    ws_record_t *record = record_of(storage_of(world), id);
    if (record == NULL) return NMO_ERR_NOT_FOUND;
    record->flags = flags;
    return NMO_OK;
}

/* ---- queries ---- */

static bool table_matches(const nmo_world_t *world, const ws_table_t *table,
                          const nmo_world_query_desc_t *desc)
{
    if (desc->class_id == 0) return true;
    if (!desc->derived) return table->class_id == desc->class_id;
    return nmo_world_class_is_a(world, table->class_id, desc->class_id);
}

/* In class order: cursor[0] the table (by class), cursor[1] its segment, cursor[2] the row (or
   minimum ID watermark when merging two sibling segments of the same window). */
static bool next_by_class(nmo_world_iter_t *it)
{
    const nmo_world_t *world = it->world;
    const ws_storage_t *st = storage_of(world);
    const nmo_world_query_desc_t *desc = &it->desc;
    bool ranged = desc->first_id != 0 || desc->last_id != 0;
    for (; it->cursor[0] < st->table_count; it->cursor[0]++, it->cursor[1] = it->cursor[2] = 0) {
        const ws_table_t *table = st->tables[it->cursor[0]].table;
        if (!table_matches(world, table, desc)) continue;
        for (; it->cursor[1] < table->segment_count; it->cursor[1]++, it->cursor[2] = 0) {
            size_t s = it->cursor[1];
            const ws_segment_t *segment = st->segments[table->segments[s].segment];
            if (ranged && (segment->window.first > desc->last_id ||
                           segment->window.last < desc->first_id)) {
                if (s + 1u < table->segment_count &&
                    table->segments[s + 1u].first == table->segments[s].first) {
                    it->cursor[1]++;
                }
                continue;
            }
            if (s + 1u < table->segment_count &&
                table->segments[s + 1u].first == table->segments[s].first) {
                const ws_segment_t *other = st->segments[table->segments[s + 1u].segment];
                nmo_object_id_t lo = it->cursor[2] != 0
                                         ? (nmo_object_id_t)it->cursor[2]
                                         : (ranged && desc->first_id > 1u ? desc->first_id : 1u);
                nmo_object_id_t hi =
                    ranged && desc->last_id < segment->window.last ? desc->last_id
                                                                   : segment->window.last;
                if (lo <= hi) {
                    uint32_t lim0 = row_after_id(segment, hi);
                    uint32_t r0 = first_live_row(segment, row_of_id(segment, lo), lim0);
                    uint32_t lim1 = row_after_id(other, hi);
                    uint32_t r1 = first_live_row(other, row_of_id(other, lo), lim1);
                    bool has0 = r0 < lim0, has1 = r1 < lim1;
                    if (has0 || has1) {
                        const ws_segment_t *winner =
                            (!has1 || (has0 && segment->ids[r0] < other->ids[r1])) ? segment
                                                                                    : other;
                        uint32_t row = winner == segment ? r0 : r1;
                        uint32_t limit = winner == segment ? lim0 : lim1;
                        if (has0 && has1) {
                            nmo_object_id_t other_id =
                                winner == segment ? other->ids[r1] : segment->ids[r0];
                            uint32_t stop = row_of_id(winner, other_id);
                            if (stop < limit) limit = stop;
                        }
                        uint32_t end = first_dead_row(winner, row + 1u, limit);
                        it->cursor[2] = (size_t)winner->ids[end - 1u] + 1u;
                        it->ids = winner->ids + row;
                        it->count = end - row;
                        it->row = row_at(winner, row);
                        return true;
                    }
                }
                it->cursor[1]++;
                continue;
            }
            uint32_t from = (uint32_t)it->cursor[2], limit = segment->count;
            if (ranged) {
                uint32_t first_row = row_of_id(segment, desc->first_id);
                if (from < first_row) from = first_row;
                limit = row_after_id(segment, desc->last_id);
            }
            uint32_t row = first_live_row(segment, from, limit);
            if (row == limit) continue;
            uint32_t end = first_dead_row(segment, row + 1u, limit);
            it->cursor[2] = end;
            it->ids = segment->ids + row;
            it->count = end - row;
            it->row = row_at(segment, row);
            return true;
        }
    }
    return false;
}

/* In engine (ID) order across classes, from the index: a range is a run of consecutive IDs in
   consecutive rows of one segment. cursor[0]: the next ID to look at (0 before the first
   call), cursor[1]: 1 once the walk is over. */
static bool next_by_id(nmo_world_iter_t *it)
{
    const nmo_world_t *world = it->world;
    const ws_storage_t *st = storage_of(world);
    const nmo_world_query_desc_t *desc = &it->desc;
    if (it->cursor[1] != 0) return false;
    nmo_object_id_t id = it->cursor[0] != 0 ? (nmo_object_id_t)it->cursor[0]
                                            : (desc->first_id != 0 ? desc->first_id : 1u);
    bool ranged = desc->first_id != 0 || desc->last_id != 0;
    nmo_object_id_t last = ranged ? desc->last_id : UINT32_MAX;
    while (id != 0 && id <= last) {
        uint32_t page = id >> WS_PAGE_BITS;
        if (page >= st->index.count) break;
        if (st->index.pages[page] == NULL) {
            id = (page + 1u) << WS_PAGE_BITS;
            continue;
        }
        const ws_slot_t *slot = slot_of(st, id);
        id++;
        if (slot == NULL) continue;
        const ws_segment_t *segment = segment_of(st, slot);
        if (!table_matches(world, segment->table, desc)) continue;
        uint32_t n = 1;
        while (id != 0 && id <= last) {
            const ws_slot_t *next = slot_of(st, id);
            if (next == NULL || next->segment != slot->segment || next->row != slot->row + n) break;
            id++;
            n++;
        }
        it->cursor[0] = id;
        it->cursor[1] = id == 0;   /* past the last ID there is */
        it->ids = segment->ids + slot->row;
        it->count = n;
        it->row = row_at(segment, slot->row);
        return true;
    }
    it->cursor[1] = 1;
    return false;
}

/* Every class (class 0) goes in engine order whatever the order asked, as the document
   backend walks it; one class takes the class path in either order */
bool nmo_world_storage_query_next(nmo_world_iter_t *it)
{
    const nmo_world_query_desc_t *desc = &it->desc;
    bool by_class = desc->class_id != 0 && (!desc->derived || desc->order == NMO_WORLD_ORDER_CLASS);
    return by_class ? next_by_class(it) : next_by_id(it);
}

/* ---- the storage itself ---- */

/* The objects still there lose their components as a removal takes them: hooks first, with
   the structure locked */
void nmo_world_storage_destroy(nmo_world_t *world)
{
    ws_storage_t *st = storage_of(world);
    st->hook_depth++;
    for (uint32_t s = 0; s < st->segment_count; s++) {
        ws_segment_t *segment = st->segments[s];
        for (uint32_t row = 0; row < segment->count; row++) {
            /* hidden objects too: a row whose ID's slot is this row */
            const ws_slot_t *slot = slot_held(st, segment->ids[row]);
            if (slot != NULL && st->segments[slot->segment - 1u] == segment && slot->row == row) {
                run_column_hooks(world, st, segment, row, WS_HOOK_REMOVE);
                release_state(world, segment, row);
            }
        }
    }
    for (uint32_t i = 0; i < st->component_count; i++) {
        const ws_component_t *component = &st->components[i];
        for (uint32_t e = 1; e <= component->count; e++) {
            run_hook(world, st, component, WS_HOOK_REMOVE, component->owners[e - 1u],
                     sparse_data(component, e));
        }
    }
    for (uint32_t s = 0; s < st->segment_count; s++) free_segment(world, st->segments[s]);
    for (uint32_t t = 0; t < st->table_count; t++) {
        free_table_fields(world, st->tables[t].table);
    }
    free_pages(world, &st->index);
    for (uint32_t i = 0; i < st->component_count; i++) {
        ws_component_t *component = &st->components[i];
        free_pages(world, &component->index);
        ws_free(world, component->data);
        ws_free(world, component->owners);
        ws_free(world, component->classes);
    }
    if (st->arena != NULL) nmo_arena_destroy(st->arena);
    for (uint32_t b = 0; b < st->name_bucket_count; b++) {
        ws_name_node_t *node = st->name_buckets[b].head;
        while (node != NULL) {
            ws_name_node_t *next = node->next;
            ws_free(world, node);
            node = next;
        }
    }
    while (st->free_name_nodes != NULL) {
        ws_name_node_t *next = st->free_name_nodes->next;
        ws_free(world, st->free_name_nodes);
        st->free_name_nodes = next;
    }
    ws_free(world, st->name_buckets);
    ws_free(world, st->stateless);
    ws_free(world, st->components);
    ws_free(world, st->segments);
    ws_free(world, st->tables);
    ws_free(world, st->windows);
    ws_free(world, st);
    world->impl = NULL;
}

nmo_status_t nmo_world_storage_open(nmo_world_t *world)
{
    ws_storage_t *st = ws_alloc(world, sizeof(*st), _Alignof(ws_storage_t));
    if (st == NULL) return NMO_ERR_NOMEM;
    st->next_id = 1;
    st->layout_version = 1;
    world->impl = st;
    return NMO_OK;
}

uint32_t nmo_world_layout_version(const nmo_world_t *world)
{
    const ws_storage_t *st = world != NULL ? storage_of(world) : NULL;
    return st != NULL ? st->layout_version : 0u;
}

uint32_t nmo_world_sparse_slice(const nmo_world_t *world, nmo_component_id_t c, void **out_data,
                                const nmo_object_id_t **out_owners, uint32_t *out_stride)
{
    if (out_data != NULL) *out_data = NULL;
    if (out_owners != NULL) *out_owners = NULL;
    if (out_stride != NULL) *out_stride = 0u;
    const ws_storage_t *st = world != NULL ? storage_of(world) : NULL;
    const ws_component_t *component = st != NULL ? component_of(st, c) : NULL;
    if (component == NULL || component->kind != NMO_COMPONENT_SPARSE) return 0u;
    if (out_data != NULL) *out_data = component->data;
    if (out_owners != NULL) *out_owners = component->owners;
    if (out_stride != NULL) *out_stride = component->stride;
    return component->count;
}
