/**
 * @file kernel/world/storage.c
 * @brief The world's own storage: one table per class, segments per ID window, paged ID index,
 *        and sparse/dense component lifecycle.
 *
 * Everything lives in the world's allocator, so a world on a region's allocator is checkpointed
 * with the region. Tables and segments are allocated one by one: adding a table or segment
 * never moves another's rows.
 *
 * While a component hook runs, the world refuses to add or remove objects or sparse components,
 * so the rows a hook's caller holds stay where they are.
 */

#include "storage_internal.h"

/* Grow the array whose pointer is at `slot` (any object pointer) from `old_count` to
   `new_count` items, zeroing the new part; false, with the array kept, out of memory. The
   pointer is read and written by memcpy, so `slot` needs no cast. */
bool eng_ws_grow(const nmo_world_t *world, void *slot, size_t item_size, size_t align,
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
    if (grown <= *capacity || !eng_ws_grow(world, slot, item_size, align, count, grown)) {
        return false;
    }
    *capacity = grown;
    return true;
}

ws_name_node_t *eng_ws_alloc_name_node(const nmo_world_t *world, ws_storage_t *st)
{
    if (st->free_name_nodes != NULL) {
        ws_name_node_t *node = st->free_name_nodes;
        st->free_name_nodes = node->next;
        *node = (ws_name_node_t){0};
        return node;
    }
    return ws_alloc(world, sizeof(ws_name_node_t), _Alignof(ws_name_node_t));
}

void eng_ws_free_name_node(ws_storage_t *st, ws_name_node_t *node)
{
    if (node == NULL) return;
    node->next = st->free_name_nodes;
    st->free_name_nodes = node;
}

bool eng_ws_name_reserve(const nmo_world_t *world, ws_storage_t *st, uint32_t additional)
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
    ws_name_bucket_t *buckets =
        ws_alloc(world, sizeof(*buckets) * new_cap, _Alignof(ws_name_bucket_t));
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

void eng_ws_name_insert(ws_storage_t *st, ws_name_node_t *node, nmo_object_id_t id, uint32_t hash)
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
        eng_ws_free_name_node(st, node);
        return;
    }
    node->next = cur;
    if (prev != NULL) prev->next = node;
    else bucket->head = node;
    if (cur == NULL) bucket->tail = node;
    st->name_entry_count++;
}

void eng_ws_name_remove(ws_storage_t *st, nmo_object_id_t id, const char *name)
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
    eng_ws_free_name_node(st, cur);
}

static uint32_t align_of(uint32_t align)
{
    return align != 0 ? align : (uint32_t)NMO_MAX_ALIGN;
}

static uint32_t stride_of(uint32_t size, uint32_t align)
{
    return (size + align - 1u) / align * align;
}

/* ---- paged indexes ---- */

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
        if (!eng_ws_grow(world, &index->pages, sizeof(void *), _Alignof(void *), index->count,
                         (size_t)page + 1u) ||
            !eng_ws_grow(world, &index->counts, sizeof(*index->counts), _Alignof(uint16_t),
                         index->count, (size_t)page + 1u) ||
            (track_removed &&
             !eng_ws_grow(world, &index->removed, sizeof(*index->removed), _Alignof(uint16_t),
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

/* ---- tables and segments ---- */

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
        if (!eng_ws_grow(world, &table->strides, sizeof(*table->strides), _Alignof(uint32_t),
                         old_cap, new_cap) ||
            !eng_ws_grow(world, &table->aligns, sizeof(*table->aligns), _Alignof(uint32_t), old_cap,
                         new_cap) ||
            !eng_ws_grow(world, &table->column_component, sizeof(*table->column_component),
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
ws_table_t *eng_ws_make_table(const nmo_world_t *world, ws_storage_t *st, nmo_class_id_t class_id)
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
uint32_t eng_ws_segment_index_for(const nmo_world_t *world, ws_storage_t *st, ws_table_t *table,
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

/* Room for `capacity` rows, at least the segment's count; every column, the IDs, records and
   live bits move */
bool eng_ws_resize_rows(const nmo_world_t *world, ws_segment_t *segment, uint32_t capacity)
{
    const ws_table_t *table = segment->table;
    void **columns = table->column_count != 0
        ? nmo_alloc(world->scratch_allocator, table->column_count * sizeof(*columns), _Alignof(void *))
        : NULL;
    if (columns != NULL) memset(columns, 0, table->column_count * sizeof(*columns));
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
            nmo_free(world->scratch_allocator, columns);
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
    nmo_free(world->scratch_allocator, columns);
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
    return eng_ws_resize_rows(world, segment, capacity);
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
    if (!eng_ws_grow(world, &st->components, sizeof(*st->components), _Alignof(ws_component_t),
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
            !eng_ws_grow(world, &component->data, component->stride, component->align,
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

/* ---- state arena helpers shared with storage_query.c ---- */

nmo_status_t eng_ws_ensure_arena(const nmo_world_t *world, ws_storage_t *st)
{
    if (st->arena == NULL) st->arena = nmo_object_state_arena_create(world->allocator, 64u * 1024u);
    return st->arena != NULL ? NMO_OK : NMO_ERR_NOMEM;
}

/* Free what a row's state holds outside the arena (its arrays), plus per-row detached CoW buffers
   and runtime state arena, before the state goes or is written over; state bytes are left zero */
void eng_ws_release_state(const nmo_world_t *world, ws_segment_t *segment, uint32_t row)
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

static void reclaim_segment(const nmo_world_t *world, ws_storage_t *st, ws_segment_t *segment);

/* Add object `id` named `name`, which the world copies, or with `borrowed` keeps: a name of a
   loaded document, which outlives the row */
nmo_status_t eng_ws_add_row(nmo_world_t *world, nmo_object_id_t id, nmo_class_id_t class_id,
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
        if (!eng_ws_name_reserve(world, st, 1u) ||
            (name_node = eng_ws_alloc_name_node(world, st)) == NULL) {
            ws_free(world, copy);
            return NMO_ERR_NOMEM;
        }
    }
    if (slot == NULL || (!borrowed && name != NULL && copy == NULL)) {
        eng_ws_free_name_node(st, name_node);
        ws_free(world, copy);
        return NMO_ERR_NOMEM;
    }
    ws_table_t *table = table_of_class(st, class_id);
    bool made_table = table == NULL, made_segment = false;
    if (made_table && (table = eng_ws_make_table(world, st, class_id)) == NULL) {
        eng_ws_free_name_node(st, name_node);
        ws_free(world, copy);
        return NMO_ERR_NOMEM;
    }
    uint32_t segment_at = eng_ws_segment_index_for(world, st, table, window, loaded, &made_segment);
    ws_segment_t *segment = segment_at != UINT32_MAX ? st->segments[segment_at] : NULL;
    /* Only adding to this segment can invalidate borrows of surviving rows.
       Compaction leaves room for this insertion even if shrinking fails. */
    if (segment != NULL && segment->held_count < segment->capacity) {
        reclaim_segment(world, st, segment);
    }
    if (segment == NULL || !reserve_rows(world, segment, segment->count + 1u)) {
        if (made_segment) drop_segment(world, st, segment_at);
        if (made_table) drop_table(world, st, table);
        eng_ws_free_name_node(st, name_node);
        ws_free(world, copy);
        return NMO_ERR_NOMEM;
    }
    uint32_t row = row_of_id(segment, id);
    open_row(st, segment, row);
    segment->ids[row] = id;
    segment->records[row] = borrowed ? (ws_record_t){.name = name}
                                     : (ws_record_t){.name = copy, .owns_name = copy != NULL};
    if (name_node != NULL) eng_ws_name_insert(st, name_node, id, ws_hash_name(name));
    bit_set(segment->live, row, true);
    for (uint32_t c = 0; c < table->column_count; c++) {
        if (has_column(segment, c)) memset(cell(segment, c, row), 0, table->strides[c]);
    }
    *slot = (ws_slot_t){segment_at + 1u, row};
    segment->held_count++;
    st->index.counts[id >> WS_PAGE_BITS]++;
    segment->records[row].registration = st->free_count
        ? st->free_registrations[--st->free_count] : ++st->registration_count;
    st->object_count++;
    run_column_hooks(world, st, segment, row, WS_HOOK_ADD);
    return NMO_OK;
}

nmo_status_t nmo_world_storage_add(nmo_world_t *world, nmo_object_id_t id,
                                   nmo_class_id_t class_id, const char *name)
{
    return eng_ws_add_row(world, id, class_id, name, false, false);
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
    if (segment->loaded) return;
    if (segment->count >= 16u && segment->held_count <= segment->count / 2u) {
        compact_segment(st, segment);
    }
    if (segment->capacity < 32u || segment->count > segment->capacity / 4u) return;
    uint32_t target = 16u;
    uint32_t want = segment->count * 2u;
    while (target < want && target <= UINT32_MAX / 2u) target *= 2u;
    if (target <= segment->capacity / 2u) {
        (void)eng_ws_resize_rows(world, segment, target);
    }
}

uint32_t eng_world_registration(const nmo_world_t *world, nmo_object_id_t id)
{
    const ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_held(st, id);
    return slot ? segment_of(st, slot)->records[slot->row].registration : 0;
}

nmo_status_t nmo_world_storage_remove(nmo_world_t *world, nmo_object_id_t id)
{
    return eng_world_unregister(world, id, false);
}

/* CKObjectManager reuses dynamic registrations in reverse release order. The world ID
   itself stays retired, so stale references cannot resolve to a newly registered object. */
nmo_status_t eng_world_unregister(nmo_world_t *world, nmo_object_id_t id, bool recycle)
{
    ws_storage_t *st = storage_of(world);
    if (st->hook_depth != 0) return NMO_ERR_INVALID_STATE;
    ws_slot_t *slot = slot_held(st, id);
    if (slot == NULL) return NMO_ERR_NOT_FOUND;
    ws_segment_t *segment = segment_of(st, slot);
    uint32_t row = slot->row;
    if (recycle && !ws_room(world, &st->free_registrations, sizeof(uint32_t), _Alignof(uint32_t),
                            st->free_count, &st->free_capacity, 16u)) return NMO_ERR_NOMEM;
    run_column_hooks(world, st, segment, row, WS_HOOK_REMOVE);
    eng_ws_release_state(world, segment, row);
    for (uint32_t i = 0; i < st->component_count; i++) {
        ws_component_t *component = &st->components[i];
        uint32_t *entry =
            component->kind == NMO_COMPONENT_SPARSE ? sparse_entry(component, id) : NULL;
        if (entry != NULL) sparse_take(world, st, component, entry, id);
    }
    if (segment->records[row].name != NULL) eng_ws_name_remove(st, id, segment->records[row].name);
    drop_name(world, &segment->records[row]);
    if (recycle) st->free_registrations[st->free_count++] = segment->records[row].registration;
    segment->records[row] = (ws_record_t){0};
    bit_set(segment->live, row, false);
    ++world->visibility_version;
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
    while (segment->count > 0 && slot_held(st, segment->ids[segment->count - 1u]) == NULL) {
        segment->count--;
    }
    if (segment->count == 0) reclaim_segment(world, st, segment);
    return NMO_OK;
}

/* ---- the storage itself ---- */

/* The objects still there lose their components as a removal takes them: hooks first, with
   the structure locked */
void nmo_world_storage_release_components(nmo_world_t *world)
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
                eng_ws_release_state(world, segment, row);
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
}

void nmo_world_storage_destroy(nmo_world_t *world)
{
    nmo_world_storage_release_components(world);
    ws_storage_t *st = storage_of(world);
    for (uint32_t s = 0; s < st->segment_count; s++) free_segment(world, st->segments[s]);
    for (uint32_t t = 0; t < st->table_count; t++) {
        free_table_fields(world, st->tables[t].table);
    }
    ws_free(world, st->free_registrations);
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
