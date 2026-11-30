/**
 * @file kernel/world/storage.c
 * @brief The world's own storage: one table per class, the class's objects in
 *        one segment per ID window with rows in ID order, an index from ID to
 *        row, and sparse components by ID.
 *
 * Everything lives in the world's allocator, so a world on a region's
 * allocator is checkpointed with the region. Tables and segments are allocated
 * one by one: adding a table or segment never moves another's rows. A removed
 * object leaves a dead row behind; rows are never swapped or compacted.
 */

#include "world.h"

#include "type/nmo_type_query.h"

#include <stdlib.h>
#include <string.h>

#define WS_PAGE_BITS 12u
#define WS_PAGE_SIZE (1u << WS_PAGE_BITS)
#define WS_COLUMNS_MAX 16u
#define WS_NO_COMPONENT 0xFFFFu

typedef struct ws_record {
    char *name;   /* owned */
    uint32_t flags;
} ws_record_t;

typedef struct ws_segment {
    uint32_t table;
    nmo_object_id_t window_first, window_last;
    uint32_t count, capacity;
    uint64_t *live;               /* one bit per row */
    nmo_object_id_t *ids;         /* rising */
    ws_record_t *records;
    void *columns[WS_COLUMNS_MAX];
} ws_segment_t;

typedef struct ws_table {
    nmo_class_id_t class_id;
    uint32_t column_count;
    uint32_t strides[WS_COLUMNS_MAX];
    uint32_t aligns[WS_COLUMNS_MAX];
    nmo_component_id_t column_component[WS_COLUMNS_MAX]; /* WS_NO_COMPONENT for the state */
    uint8_t column_of[NMO_WORLD_COMPONENT_MAX];
    uint32_t *segments;           /* storage segment indices, by window */
    uint32_t segment_count, segment_capacity;
} ws_table_t;

typedef struct ws_slot {
    uint32_t segment;             /* storage segment index + 1; 0 for none */
    uint32_t row;
} ws_slot_t;

typedef struct ws_window {
    nmo_object_id_t first, last;
} ws_window_t;

typedef struct ws_component {
    nmo_component_kind_t kind;
    uint32_t size, align;
    nmo_class_id_t *classes;
    size_t class_count;
    nmo_component_hooks_t hooks;
    /* Sparse: pages of entry index + 1 by ID, entries packed */
    uint32_t **pages;
    uint32_t page_count;
    uint8_t *data;
    nmo_object_id_t *owners;
    uint32_t count, capacity;
} ws_component_t;

typedef struct ws_storage {
    nmo_object_id_t next_id;
    ws_window_t *windows;
    uint32_t window_count, window_capacity;
    ws_table_t **tables;
    uint32_t table_count, table_capacity;
    uint32_t *table_order;        /* table indices by class ID */
    ws_segment_t **segments;
    uint32_t segment_count, segment_capacity;
    ws_slot_t **pages;
    uint32_t page_count;
    ws_component_t *components;   /* ID: NMO_WORLD_CLASS_LIMIT + index */
    uint32_t component_count;
    uint32_t object_count;
} ws_storage_t;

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
    void *items;
    memcpy(&items, slot, sizeof(items));
    void *grown = ws_alloc(world, item_size * new_count, align);
    if (grown == NULL) return false;
    if (items != NULL && old_count != 0) memcpy(grown, items, item_size * old_count);
    ws_free(world, items);
    memcpy(slot, &grown, sizeof(grown));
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

static bool bit_get(const uint64_t *bits, uint32_t i)
{
    return (bits[i >> 6] >> (i & 63u)) & 1u;
}

static void bit_set(uint64_t *bits, uint32_t i, bool on)
{
    if (on) bits[i >> 6] |= (uint64_t)1 << (i & 63u);
    else bits[i >> 6] &= ~((uint64_t)1 << (i & 63u));
}

/* ---- the index ---- */

static ws_slot_t *slot_of(const ws_storage_t *st, nmo_object_id_t id)
{
    uint32_t page = id >> WS_PAGE_BITS;
    if (page >= st->page_count || st->pages[page] == NULL) return NULL;
    ws_slot_t *slot = &st->pages[page][id & (WS_PAGE_SIZE - 1u)];
    return slot->segment != 0 ? slot : NULL;
}

static ws_slot_t *ensure_slot(const nmo_world_t *world, ws_storage_t *st, nmo_object_id_t id)
{
    uint32_t page = id >> WS_PAGE_BITS;
    if (page >= st->page_count) {
        if (!ws_grow(world, &st->pages, sizeof(*st->pages), _Alignof(ws_slot_t *),
                     st->page_count, (size_t)page + 1u)) {
            return NULL;
        }
        st->page_count = page + 1u;
    }
    if (st->pages[page] == NULL) {
        st->pages[page] = ws_alloc(world, sizeof(ws_slot_t) * WS_PAGE_SIZE, _Alignof(ws_slot_t));
        if (st->pages[page] == NULL) return NULL;
    }
    return &st->pages[page][id & (WS_PAGE_SIZE - 1u)];
}

static const ws_window_t *window_of(const ws_storage_t *st, nmo_object_id_t id)
{
    uint32_t low = 0, high = st->window_count;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2u;
        if (st->windows[mid].first <= id) low = mid + 1u;
        else high = mid;
    }
    if (low == 0) return NULL;
    const ws_window_t *window = &st->windows[low - 1u];
    return id <= window->last ? window : NULL;
}

/* ---- tables and segments ---- */

static ws_table_t *table_of_class(const ws_storage_t *st, nmo_class_id_t class_id)
{
    uint32_t low = 0, high = st->table_count;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2u;
        nmo_class_id_t at = st->tables[st->table_order[mid]]->class_id;
        if (at == class_id) return st->tables[st->table_order[mid]];
        if (at < class_id) low = mid + 1u;
        else high = mid;
    }
    return NULL;
}

static bool add_column(ws_table_t *table, uint32_t size, uint32_t align, nmo_component_id_t c)
{
    if (table->column_count >= WS_COLUMNS_MAX || size == 0) return false;
    uint32_t column = table->column_count++;
    table->strides[column] = (size + align - 1u) / align * align;
    table->aligns[column] = align;
    table->column_component[column] = c;
    return true;
}

static uint32_t align_of(uint32_t align)
{
    return align != 0 ? align : (uint32_t)_Alignof(max_align_t);
}

static ws_table_t *make_table(const nmo_world_t *world, ws_storage_t *st, nmo_class_id_t class_id)
{
    ws_table_t *table = ws_alloc(world, sizeof(*table), _Alignof(ws_table_t));
    if (table == NULL) return NULL;
    table->class_id = class_id;
    memset(table->column_of, NMO_WORLD_NO_COLUMN, sizeof(table->column_of));
    /* The class's state struct, its own type's or its nearest registered ancestor's: column 0,
       every layer the class has. A class with no layer (a chunk-only object) has no state. */
    const nmo_type_descriptor_t *type =
        class_id < NMO_WORLD_CLASS_LIMIT && world->row_of[class_id] != 0
            ? nmo_type_registry_find_by_class_id_inherited(world->types, class_id) : NULL;
    if (type != NULL && type->size != 0 &&
        add_column(table, type->size, align_of(type->alignment), WS_NO_COMPONENT)) {
        memcpy(table->column_of, nmo_world_class_columns(world, class_id), NMO_WORLD_CLASS_LIMIT);
    }
    for (uint32_t i = 0; i < st->component_count; i++) {
        const ws_component_t *component = &st->components[i];
        bool carries = false;
        for (size_t k = 0; component->kind == NMO_COMPONENT_COLUMN && k < component->class_count; k++) {
            carries = carries || nmo_world_class_is_a(world, class_id, component->classes[k]);
        }
        nmo_component_id_t c = (nmo_component_id_t)(NMO_WORLD_CLASS_LIMIT + i);
        if (carries) {
            if (!add_column(table, component->size, component->align, c)) {
                ws_free(world, table);
                return NULL;
            }
            table->column_of[c] = (uint8_t)(table->column_count - 1u);
        }
    }
    uint32_t index = st->table_count;
    if (index == st->table_capacity) {
        uint32_t capacity = st->table_capacity ? st->table_capacity * 2u : 16u;
        if (!ws_grow(world, &st->tables, sizeof(*st->tables), _Alignof(ws_table_t *),
                     st->table_count, capacity) ||
            !ws_grow(world, &st->table_order, sizeof(*st->table_order),
                     _Alignof(uint32_t), st->table_count, capacity)) {
            ws_free(world, table);
            return NULL;
        }
        st->table_capacity = capacity;
    }
    st->tables[index] = table;
    uint32_t at = st->table_count;
    while (at > 0 && st->tables[st->table_order[at - 1u]]->class_id > class_id) {
        st->table_order[at] = st->table_order[at - 1u];
        at--;
    }
    st->table_order[at] = index;
    st->table_count++;
    return table;
}

static uint32_t table_index(const ws_storage_t *st, const ws_table_t *table)
{
    for (uint32_t i = 0; i < st->table_count; i++) {
        if (st->tables[i] == table) return i;
    }
    return UINT32_MAX;
}

/* The table's segment for the window, made when missing; its storage index or UINT32_MAX */
static uint32_t segment_for(const nmo_world_t *world, ws_storage_t *st, ws_table_t *table,
                            uint32_t table_at, const ws_window_t *window)
{
    uint32_t low = 0, high = table->segment_count;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2u;
        nmo_object_id_t first = st->segments[table->segments[mid]]->window_first;
        if (first == window->first) return table->segments[mid];
        if (first < window->first) low = mid + 1u;
        else high = mid;
    }
    ws_segment_t *segment = ws_alloc(world, sizeof(*segment), _Alignof(ws_segment_t));
    if (segment == NULL) return UINT32_MAX;
    *segment = (ws_segment_t){
        .table = table_at, .window_first = window->first, .window_last = window->last,
    };
    if (table->segment_count == table->segment_capacity) {
        uint32_t capacity = table->segment_capacity ? table->segment_capacity * 2u : 4u;
        if (!ws_grow(world, &table->segments, sizeof(*table->segments),
                     _Alignof(uint32_t), table->segment_count, capacity)) {
            ws_free(world, segment);
            return UINT32_MAX;
        }
        table->segment_capacity = capacity;
    }
    if (st->segment_count == st->segment_capacity) {
        uint32_t capacity = st->segment_capacity ? st->segment_capacity * 2u : 16u;
        if (!ws_grow(world, &st->segments, sizeof(*st->segments),
                     _Alignof(ws_segment_t *), st->segment_count, capacity)) {
            ws_free(world, segment);
            return UINT32_MAX;
        }
        st->segment_capacity = capacity;
    }
    uint32_t index = st->segment_count++;
    st->segments[index] = segment;
    memmove(table->segments + low + 1u, table->segments + low,
            (table->segment_count - low) * sizeof(*table->segments));
    table->segments[low] = index;
    table->segment_count++;
    return index;
}

/* Room for `needed` rows; every column, the IDs, records and live bits move */
static bool reserve_rows(const nmo_world_t *world, const ws_table_t *table, ws_segment_t *segment,
                         uint32_t needed)
{
    if (needed <= segment->capacity) return true;
    uint32_t capacity = segment->capacity ? segment->capacity * 2u : 8u;
    while (capacity < needed) capacity *= 2u;
    void *columns[WS_COLUMNS_MAX] = {NULL};
    nmo_object_id_t *ids = ws_alloc(world, sizeof(*ids) * capacity, _Alignof(nmo_object_id_t));
    ws_record_t *records = ws_alloc(world, sizeof(*records) * capacity, _Alignof(ws_record_t));
    uint64_t *live = ws_alloc(world, sizeof(*live) * ((capacity + 63u) / 64u), _Alignof(uint64_t));
    bool ok = ids != NULL && records != NULL && live != NULL;
    for (uint32_t c = 0; ok && c < table->column_count; c++) {
        columns[c] = ws_alloc(world, (size_t)table->strides[c] * capacity, table->aligns[c]);
        ok = columns[c] != NULL;
    }
    if (!ok) {
        ws_free(world, ids);
        ws_free(world, records);
        ws_free(world, live);
        for (uint32_t c = 0; c < table->column_count; c++) ws_free(world, columns[c]);
        return false;
    }
    if (segment->count != 0) {
        memcpy(ids, segment->ids, sizeof(*ids) * segment->count);
        memcpy(records, segment->records, sizeof(*records) * segment->count);
        memcpy(live, segment->live, sizeof(*live) * ((segment->count + 63u) / 64u));
        for (uint32_t c = 0; c < table->column_count; c++) {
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
    segment->ids = ids;
    segment->records = records;
    segment->live = live;
    segment->capacity = capacity;
    return true;
}

/* The first row whose ID is not below `id` */
static uint32_t lower_bound(const ws_segment_t *segment, nmo_object_id_t id)
{
    uint32_t low = 0, high = segment->count;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2u;
        if (segment->ids[mid] < id) low = mid + 1u;
        else high = mid;
    }
    return low;
}

static void *cell(const ws_table_t *table, const ws_segment_t *segment, uint32_t column, uint32_t row)
{
    return (uint8_t *)segment->columns[column] + (size_t)row * table->strides[column];
}

/* Open a row for `id` at `at`, moving the rows after it up by one */
static void open_row(ws_storage_t *st, const ws_table_t *table, ws_segment_t *segment,
                     uint32_t segment_at, uint32_t at)
{
    uint32_t moved = segment->count - at;
    if (moved != 0) {
        memmove(segment->ids + at + 1u, segment->ids + at, sizeof(*segment->ids) * moved);
        memmove(segment->records + at + 1u, segment->records + at, sizeof(*segment->records) * moved);
        for (uint32_t c = 0; c < table->column_count; c++) {
            memmove(cell(table, segment, c, at + 1u), cell(table, segment, c, at),
                    (size_t)table->strides[c] * moved);
        }
        for (uint32_t row = segment->count; row > at; row--) {
            bit_set(segment->live, row, bit_get(segment->live, row - 1u));
            ws_slot_t *slot = slot_of(st, segment->ids[row]);
            if (slot != NULL && slot->segment == segment_at + 1u) slot->row = row;
        }
    }
    segment->count++;
}

/* ---- components ---- */

static ws_component_t *component_of(const ws_storage_t *st, nmo_component_id_t c)
{
    if (c < NMO_WORLD_CLASS_LIMIT || c - NMO_WORLD_CLASS_LIMIT >= st->component_count) return NULL;
    return &st->components[c - NMO_WORLD_CLASS_LIMIT];
}

static uint32_t *sparse_entry(const ws_component_t *component, nmo_object_id_t id)
{
    uint32_t page = id >> WS_PAGE_BITS;
    if (page >= component->page_count || component->pages[page] == NULL) return NULL;
    uint32_t *entry = &component->pages[page][id & (WS_PAGE_SIZE - 1u)];
    return *entry != 0 ? entry : NULL;
}

static void *sparse_data(const ws_component_t *component, uint32_t entry)
{
    return component->data + (size_t)(entry - 1u) * component->size;
}

static nmo_status_t storage_register(nmo_world_t *world, const nmo_component_desc_t *desc,
                                     nmo_component_id_t *out)
{
    ws_storage_t *st = storage_of(world);
    if (st->table_count != 0) return NMO_ERR_INVALID_STATE;
    if ((desc->kind != NMO_COMPONENT_COLUMN && desc->kind != NMO_COMPONENT_SPARSE) || desc->size == 0 ||
        (desc->align & (desc->align - 1u)) != 0 ||
        (desc->kind == NMO_COMPONENT_COLUMN && (desc->classes == NULL || desc->class_count == 0))) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (NMO_WORLD_CLASS_LIMIT + st->component_count >= NMO_WORLD_COMPONENT_MAX) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }
    nmo_class_id_t *classes = NULL;
    if (desc->kind == NMO_COMPONENT_COLUMN) {
        classes = ws_alloc(world, sizeof(*classes) * desc->class_count, _Alignof(nmo_class_id_t));
        if (classes == NULL) return NMO_ERR_NOMEM;
        memcpy(classes, desc->classes, sizeof(*classes) * desc->class_count);
    }
    if (!ws_grow(world, &st->components, sizeof(*st->components),
                 _Alignof(ws_component_t), st->component_count, st->component_count + 1u)) {
        ws_free(world, classes);
        return NMO_ERR_NOMEM;
    }
    st->components[st->component_count] = (ws_component_t){
        .kind = desc->kind, .size = desc->size, .align = align_of(desc->align),
        .classes = classes, .class_count = classes != NULL ? desc->class_count : 0, .hooks = desc->hooks,
    };
    *out = (nmo_component_id_t)(NMO_WORLD_CLASS_LIMIT + st->component_count++);
    return NMO_OK;
}

static void *storage_sparse_ensure(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    ws_storage_t *st = storage_of(world);
    ws_component_t *component = component_of(st, c);
    if (component == NULL || component->kind != NMO_COMPONENT_SPARSE || slot_of(st, id) == NULL) {
        return NULL;
    }
    const uint32_t *existing = sparse_entry(component, id);
    if (existing != NULL) return sparse_data(component, *existing);
    uint32_t page = id >> WS_PAGE_BITS;
    if (page >= component->page_count) {
        if (!ws_grow(world, &component->pages, sizeof(*component->pages),
                     _Alignof(uint32_t *), component->page_count, (size_t)page + 1u)) {
            return NULL;
        }
        component->page_count = page + 1u;
    }
    if (component->pages[page] == NULL) {
        component->pages[page] = ws_alloc(world, sizeof(uint32_t) * WS_PAGE_SIZE, _Alignof(uint32_t));
        if (component->pages[page] == NULL) return NULL;
    }
    if (component->count == component->capacity) {
        uint32_t capacity = component->capacity ? component->capacity * 2u : 8u;
        if (!ws_grow(world, &component->data, component->size, component->align,
                     component->count, capacity) ||
            !ws_grow(world, &component->owners, sizeof(*component->owners),
                     _Alignof(nmo_object_id_t), component->count, capacity)) {
            return NULL;
        }
        component->capacity = capacity;
    }
    uint32_t entry = ++component->count;
    component->owners[entry - 1u] = id;
    component->pages[page][id & (WS_PAGE_SIZE - 1u)] = entry;
    void *data = sparse_data(component, entry);
    memset(data, 0, component->size);
    if (component->hooks.add != NULL) component->hooks.add(component->hooks.user, world, id, data);
    return sparse_data(component, entry);
}

static void sparse_take(nmo_world_t *world, ws_component_t *component, uint32_t *entry,
                        nmo_object_id_t id)
{
    uint32_t at = *entry;
    if (component->hooks.remove != NULL) {
        component->hooks.remove(component->hooks.user, world, id, sparse_data(component, at));
    }
    uint32_t last = component->count;
    if (at != last) {
        memcpy(sparse_data(component, at), sparse_data(component, last), component->size);
        nmo_object_id_t moved = component->owners[last - 1u];
        component->owners[at - 1u] = moved;
        *sparse_entry(component, moved) = at;
    }
    *entry = 0;
    component->count--;
}

static nmo_status_t storage_sparse_remove(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    ws_storage_t *st = storage_of(world);
    ws_component_t *component = component_of(st, c);
    if (component == NULL || component->kind != NMO_COMPONENT_SPARSE) return NMO_ERR_INVALID_ARGUMENT;
    uint32_t *entry = sparse_entry(component, id);
    if (entry == NULL) return NMO_ERR_NOT_FOUND;
    sparse_take(world, component, entry, id);
    return NMO_OK;
}

/* ---- objects ---- */

static nmo_status_t storage_reserve(nmo_world_t *world, nmo_object_id_t count, nmo_object_id_t *out_first)
{
    ws_storage_t *st = storage_of(world);
    if (count > UINT32_MAX - st->next_id) return NMO_ERR_LIMIT_EXCEEDED;
    if (st->window_count == st->window_capacity) {
        uint32_t capacity = st->window_capacity ? st->window_capacity * 2u : 8u;
        if (!ws_grow(world, &st->windows, sizeof(*st->windows), _Alignof(ws_window_t),
                     st->window_count, capacity)) {
            return NMO_ERR_NOMEM;
        }
        st->window_capacity = capacity;
    }
    st->windows[st->window_count++] = (ws_window_t){st->next_id, st->next_id + count - 1u};
    *out_first = st->next_id;
    st->next_id += count;
    return NMO_OK;
}

static void call_column_hooks(nmo_world_t *world, const ws_storage_t *st, const ws_table_t *table,
                              const ws_segment_t *segment, uint32_t row, nmo_object_id_t id, bool adding)
{
    for (uint32_t column = 0; column < table->column_count; column++) {
        const ws_component_t *component = component_of(st, table->column_component[column]);
        if (component == NULL) continue;
        void (*hook)(void *, nmo_world_t *, nmo_object_id_t, void *) =
            adding ? component->hooks.add : component->hooks.remove;
        if (hook != NULL) hook(component->hooks.user, world, id, cell(table, segment, column, row));
    }
}

static nmo_status_t storage_add(nmo_world_t *world, nmo_object_id_t id, nmo_class_id_t class_id,
                                const char *name)
{
    ws_storage_t *st = storage_of(world);
    const ws_window_t *window = window_of(st, id);
    if (window == NULL) return NMO_ERR_OUT_OF_BOUNDS;
    if (slot_of(st, id) != NULL) return NMO_ERR_ALREADY_EXISTS;
    ws_table_t *table = table_of_class(st, class_id);
    if (table == NULL && (table = make_table(world, st, class_id)) == NULL) return NMO_ERR_NOMEM;
    uint32_t segment_at = segment_for(world, st, table, table_index(st, table), window);
    if (segment_at == UINT32_MAX) return NMO_ERR_NOMEM;
    ws_segment_t *segment = st->segments[segment_at];
    ws_slot_t *slot = ensure_slot(world, st, id);
    char *copy = ws_strdup(world, name);
    if (slot == NULL || (name != NULL && copy == NULL)) {
        ws_free(world, copy);
        return NMO_ERR_NOMEM;
    }
    uint32_t at = lower_bound(segment, id);
    bool reuse = at < segment->count && segment->ids[at] == id;   /* its dead row */
    if (!reuse && !reserve_rows(world, table, segment, segment->count + 1u)) {
        ws_free(world, copy);
        return NMO_ERR_NOMEM;
    }
    if (!reuse) open_row(st, table, segment, segment_at, at);
    segment->ids[at] = id;
    segment->records[at] = (ws_record_t){.name = copy};
    bit_set(segment->live, at, true);
    for (uint32_t c = 0; c < table->column_count; c++) {
        memset(cell(table, segment, c, at), 0, table->strides[c]);
    }
    *slot = (ws_slot_t){segment_at + 1u, at};
    st->object_count++;
    call_column_hooks(world, st, table, segment, at, id, true);
    return NMO_OK;
}

static nmo_status_t storage_remove(nmo_world_t *world, nmo_object_id_t id)
{
    ws_storage_t *st = storage_of(world);
    ws_slot_t *slot = slot_of(st, id);
    if (slot == NULL) return NMO_ERR_NOT_FOUND;
    ws_segment_t *segment = st->segments[slot->segment - 1u];
    const ws_table_t *table = st->tables[segment->table];
    uint32_t row = slot->row;
    call_column_hooks(world, st, table, segment, row, id, false);
    for (uint32_t i = 0; i < st->component_count; i++) {
        ws_component_t *component = &st->components[i];
        uint32_t *entry = component->kind == NMO_COMPONENT_SPARSE ? sparse_entry(component, id) : NULL;
        if (entry != NULL) sparse_take(world, component, entry, id);
    }
    ws_free(world, segment->records[row].name);
    segment->records[row] = (ws_record_t){0};
    bit_set(segment->live, row, false);
    *slot = (ws_slot_t){0};
    st->object_count--;
    return NMO_OK;
}

/* ---- reads ---- */

static void fill_row(const ws_storage_t *st, const ws_slot_t *slot, nmo_world_row_t *out)
{
    const ws_segment_t *segment = st->segments[slot->segment - 1u];
    const ws_table_t *table = st->tables[segment->table];
    *out = (nmo_world_row_t){
        .columns = segment->columns, .strides = table->strides, .column_of = table->column_of,
        .row = slot->row, .class_id = table->class_id,
    };
}

static bool storage_resolve(const nmo_world_t *world, nmo_object_id_t id, nmo_world_row_t *out)
{
    const ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_of(st, id);
    if (slot == NULL) return false;
    fill_row(st, slot, out);
    return true;
}

static const ws_record_t *record_of(const ws_storage_t *st, nmo_object_id_t id)
{
    const ws_slot_t *slot = slot_of(st, id);
    return slot != NULL ? &st->segments[slot->segment - 1u]->records[slot->row] : NULL;
}

static nmo_class_id_t storage_class_of(const nmo_world_t *world, nmo_object_id_t id)
{
    const ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_of(st, id);
    return slot != NULL ? st->tables[st->segments[slot->segment - 1u]->table]->class_id : 0;
}

static uint32_t storage_flags(const nmo_world_t *world, nmo_object_id_t id)
{
    const ws_record_t *record = record_of(storage_of(world), id);
    return record != NULL ? record->flags : 0u;
}

static const char *storage_name(const nmo_world_t *world, nmo_object_id_t id)
{
    const ws_record_t *record = record_of(storage_of(world), id);
    return record != NULL ? record->name : NULL;
}

static void *storage_get(const nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    const ws_storage_t *st = storage_of(world);
    const ws_component_t *component = component_of(st, c);
    if (component != NULL && component->kind == NMO_COMPONENT_SPARSE) {
        const uint32_t *entry = sparse_entry(component, id);
        return entry != NULL ? sparse_data(component, *entry) : NULL;
    }
    const ws_slot_t *slot = slot_of(st, id);
    if (slot == NULL) return NULL;
    nmo_world_row_t row;
    fill_row(st, slot, &row);
    return nmo_world_row_get(&row, c);
}

/* References hold world IDs */
static nmo_object_id_t storage_ref(const nmo_world_t *world, nmo_object_id_t holder, const nmo_ref_t *ref)
{
    (void)holder;
    nmo_object_id_t id = ref->state == NMO_REF_RESOLVED ? ref->id : 0u;
    return id != 0 && slot_of(storage_of(world), id) != NULL ? id : 0u;
}

/* ---- writes ---- */

static bool storage_writable(nmo_world_t *world, nmo_object_id_t id)
{
    return slot_of(storage_of(world), id) != NULL;
}

static nmo_status_t storage_set_name(nmo_world_t *world, nmo_object_id_t id, const char *name)
{
    ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_of(st, id);
    if (slot == NULL) return NMO_ERR_NOT_FOUND;
    char *copy = ws_strdup(world, name);
    if (name != NULL && copy == NULL) return NMO_ERR_NOMEM;
    ws_record_t *record = &st->segments[slot->segment - 1u]->records[slot->row];
    ws_free(world, record->name);
    record->name = copy;
    return NMO_OK;
}

static nmo_status_t storage_set_flags(nmo_world_t *world, nmo_object_id_t id, uint32_t flags)
{
    ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_of(st, id);
    if (slot == NULL) return NMO_ERR_NOT_FOUND;
    st->segments[slot->segment - 1u]->records[slot->row].flags = flags;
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

/* The first row in [from, limit) whose live bit is `live`, a word at a time; else `limit` */
static uint32_t find_row(const uint64_t *bits, uint32_t from, uint32_t limit, bool live)
{
    while (from < limit) {
        uint64_t word = live ? bits[from >> 6] : ~bits[from >> 6];
        word >>= from & 63u;
        if (word != 0) {
            uint32_t at = from + lowest_bit(word);
            return at < limit ? at : limit;
        }
        from = (from | 63u) + 1u;
    }
    return limit;
}

/* The first row whose ID is above `id` */
static uint32_t upper_bound(const ws_segment_t *segment, nmo_object_id_t id)
{
    return id == UINT32_MAX ? segment->count : lower_bound(segment, id + 1u);
}

/* In class order: cursor[0] the table (by class), cursor[1] its segment, cursor[2] the row. A
   range is a run of live rows; the classes are in ascending ID and a table's segments in window
   (so ID) order, which is engine order for a walk of one class. */
static bool next_by_class(nmo_world_iter_t *it)
{
    const nmo_world_t *world = it->world;
    const ws_storage_t *st = storage_of(world);
    const nmo_world_query_desc_t *desc = &it->desc;
    bool ranged = desc->first_id != 0 || desc->last_id != 0;
    for (; it->cursor[0] < st->table_count; it->cursor[0]++, it->cursor[1] = 0, it->cursor[2] = 0) {
        const ws_table_t *table = st->tables[st->table_order[it->cursor[0]]];
        if (!table_matches(world, table, desc)) continue;
        for (; it->cursor[1] < table->segment_count; it->cursor[1]++, it->cursor[2] = 0) {
            const ws_segment_t *segment = st->segments[table->segments[it->cursor[1]]];
            uint32_t from = (uint32_t)it->cursor[2], limit = segment->count;
            if (ranged) {
                if (segment->window_first > desc->last_id || segment->window_last < desc->first_id) {
                    continue;
                }
                uint32_t first_row = lower_bound(segment, desc->first_id);
                if (from < first_row) from = first_row;
                limit = upper_bound(segment, desc->last_id);
            }
            uint32_t row = find_row(segment->live, from, limit, true);
            if (row == limit) continue;
            uint32_t end = find_row(segment->live, row + 1u, limit, false);
            it->cursor[2] = end;
            it->ids = segment->ids + row;
            it->count = end - row;
            it->row = (nmo_world_row_t){
                .columns = segment->columns, .strides = table->strides, .column_of = table->column_of,
                .row = row, .class_id = table->class_id,
            };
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
    nmo_object_id_t last = desc->last_id != 0 || desc->first_id != 0 ? desc->last_id : UINT32_MAX;
    while (id != 0 && id <= last) {
        uint32_t page = id >> WS_PAGE_BITS;
        if (page >= st->page_count) break;
        if (st->pages[page] == NULL) {
            id = (page + 1u) << WS_PAGE_BITS;
            continue;
        }
        const ws_slot_t *slot = slot_of(st, id);
        id++;
        if (slot == NULL) continue;
        const ws_segment_t *segment = st->segments[slot->segment - 1u];
        const ws_table_t *table = st->tables[segment->table];
        if (!table_matches(world, table, desc)) continue;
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
        fill_row(st, slot, &it->row);
        return true;
    }
    it->cursor[1] = 1;
    return false;
}

static bool storage_query_next(nmo_world_iter_t *it)
{
    const nmo_world_query_desc_t *desc = &it->desc;
    bool one_class = desc->class_id != 0 && !desc->derived;
    if (desc->order == NMO_WORLD_ORDER_CLASS || one_class) return next_by_class(it);
    return next_by_id(it);
}

/* ---- the storage itself ---- */

/* The objects still there lose their components as a removal takes them: hooks first */
static void storage_destroy(nmo_world_t *world)
{
    ws_storage_t *st = storage_of(world);
    for (uint32_t s = 0; s < st->segment_count; s++) {
        const ws_segment_t *segment = st->segments[s];
        for (uint32_t row = 0; row < segment->count; row++) {
            if (bit_get(segment->live, row)) {
                call_column_hooks(world, st, st->tables[segment->table], segment, row,
                                  segment->ids[row], false);
            }
        }
    }
    for (uint32_t i = 0; i < st->component_count; i++) {
        const ws_component_t *component = &st->components[i];
        for (uint32_t e = 1; component->hooks.remove != NULL && e <= component->count; e++) {
            component->hooks.remove(component->hooks.user, world, component->owners[e - 1u],
                                    sparse_data(component, e));
        }
    }
    for (uint32_t s = 0; s < st->segment_count; s++) {
        ws_segment_t *segment = st->segments[s];
        const ws_table_t *table = st->tables[segment->table];
        for (uint32_t row = 0; row < segment->count; row++) ws_free(world, segment->records[row].name);
        for (uint32_t c = 0; c < table->column_count; c++) ws_free(world, segment->columns[c]);
        ws_free(world, segment->ids);
        ws_free(world, segment->records);
        ws_free(world, segment->live);
        ws_free(world, segment);
    }
    for (uint32_t t = 0; t < st->table_count; t++) {
        ws_free(world, st->tables[t]->segments);
        ws_free(world, st->tables[t]);
    }
    for (uint32_t p = 0; p < st->page_count; p++) ws_free(world, st->pages[p]);
    for (uint32_t i = 0; i < st->component_count; i++) {
        ws_component_t *component = &st->components[i];
        for (uint32_t p = 0; p < component->page_count; p++) ws_free(world, component->pages[p]);
        ws_free(world, component->pages);
        ws_free(world, component->data);
        ws_free(world, component->owners);
        ws_free(world, component->classes);
    }
    ws_free(world, st->components);
    ws_free(world, st->pages);
    ws_free(world, st->segments);
    ws_free(world, st->table_order);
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
    world->impl = st;
    return NMO_OK;
}

const nmo_world_backend_t nmo_world_storage_backend = {
    .resolve = storage_resolve,
    .class_of = storage_class_of,
    .flags = storage_flags,
    .name = storage_name,
    .get = storage_get,
    .ref = storage_ref,
    .query_next = storage_query_next,
    .writable = storage_writable,
    .set_name = storage_set_name,
    .set_flags = storage_set_flags,
    .register_component = storage_register,
    .reserve = storage_reserve,
    .add = storage_add,
    .remove = storage_remove,
    .sparse_ensure = storage_sparse_ensure,
    .sparse_remove = storage_sparse_remove,
    .destroy = storage_destroy,
};
