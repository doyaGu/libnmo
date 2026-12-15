/**
 * @file kernel/world/storage_query.c
 * @brief World storage loads, state copies, field reads/writes, names and query iteration.
 */

#include "storage_internal.h"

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

static nmo_status_t acquire_row_arena(const nmo_world_t *world, ws_storage_t *st,
                                      ws_segment_t *segment, uint32_t row, nmo_arena_t **out_arena)
{
    if (segment->loaded) {
        nmo_status_t status = eng_ws_ensure_arena(world, st);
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
    eng_ws_release_state(world, segment, slot->row);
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
    eng_ws_release_state(world, target, to->row);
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
        if (!eng_ws_grow(world, &st->stateless, sizeof(*st->stateless), _Alignof(uint64_t),
                         st->stateless_words, need_words)) {
            return NMO_ERR_NOMEM;
        }
        st->stateless_words = need_words;
    }
    for (size_t i = 0; i < count; i++) {
        st->stateless[classes[i] / 64u] |= 1ull << (classes[i] % 64u);
    }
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
    eng_ws_release_state(world, segment, slot->row);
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
    nmo_status_t status =
        eng_ws_add_row(world, id, object->class_id, nmo_object_get_name(object), true, true);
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
    nmo_class_id_t *class_ids = nmo_alloc(
        world->scratch_allocator, count * sizeof(*class_ids), _Alignof(nmo_class_id_t));
    if (class_ids == NULL) return NMO_ERR_NOMEM;
    uint32_t named = 0u;
    for (size_t i = 0; i < count; i++) {
        class_ids[i] = objects[i]->class_id;
        if (nmo_object_get_name(objects[i]) != NULL) named++;
    }
    if (named != 0u && !eng_ws_name_reserve(world, st, named)) {
        nmo_free(world->scratch_allocator, class_ids);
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
        if (table == NULL && (table = eng_ws_make_table(world, st, class_id)) == NULL) {
            nmo_free(world->scratch_allocator, class_ids);
            return NMO_ERR_NOMEM;
        }
        bool made = false;
        uint32_t at = eng_ws_segment_index_for(world, st, table, window, true, &made);
        if (at == UINT32_MAX) {
            nmo_free(world->scratch_allocator, class_ids);
            return NMO_ERR_NOMEM;
        }
        ws_segment_t *segment = st->segments[at];
        uint32_t needed = segment->count + qty;
        if (needed > segment->capacity && !eng_ws_resize_rows(world, segment, needed)) {
            nmo_free(world->scratch_allocator, class_ids);
            return NMO_ERR_NOMEM;
        }
    }
    nmo_free(world->scratch_allocator, class_ids);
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
    const nmo_object_t **objects = total != 0
        ? nmo_alloc(world->scratch_allocator, total * sizeof(*objects), _Alignof(nmo_object_t *))
        : NULL;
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
    nmo_free(world->scratch_allocator, objects);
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
    void *copy = ws_alloc(world, bytes, NMO_MAX_ALIGN);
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

static inline void *storage_get_from_segment(const ws_storage_t *st, const ws_segment_t *seg,
                                             uint32_t row_idx, nmo_object_id_t id,
                                             nmo_component_id_t c)
{
    uint16_t column = NMO_WORLD_NO_COLUMN;
    if ((c & NMO_WORLD_REGISTERED_COMPONENT_BIT) == 0u) {
        if (seg->stateless) {
            return NULL;
        }
        const ws_table_t *table = seg->table;
        if (c < table->layer_limit) {
            column = table->layer_column_of[c];
        }
        if (column == NMO_WORLD_NO_COLUMN) {
            return NULL;
        }
        return (uint8_t *)seg->columns[column] + (size_t)row_idx * table->strides[column];
    }
    const ws_component_t *component = component_of(st, c);
    if (component != NULL && component->kind == NMO_COMPONENT_SPARSE) {
        const uint32_t *entry = sparse_entry(component, id);
        return entry != NULL ? sparse_data(component, *entry) : NULL;
    }
    const ws_table_t *table = seg->table;
    uint32_t idx = c & ~NMO_WORLD_REGISTERED_COMPONENT_BIT;
    if (idx < table->registered_limit) {
        column = table->registered_column_of[idx];
    }
    if (column == NMO_WORLD_NO_COLUMN) {
        return NULL;
    }
    return (uint8_t *)seg->columns[column] + (size_t)row_idx * table->strides[column];
}

void *nmo_world_storage_get(const nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    const ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_held(st, id);
    if (slot == NULL) {
        return NULL;
    }
    const ws_segment_t *seg = segment_of(st, slot);
    if (!bit_get(seg->live, slot->row)) {
        return NULL;
    }
    return storage_get_from_segment(st, seg, slot->row, id, c);
}

void *nmo_world_storage_get_held(const nmo_world_t *world, nmo_object_id_t id,
                                 nmo_component_id_t c)
{
    const ws_storage_t *st = storage_of(world);
    const ws_slot_t *slot = slot_held(st, id);
    if (slot == NULL) {
        return NULL;
    }
    return storage_get_from_segment(st, segment_of(st, slot), slot->row, id, c);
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
    if (hidden && bit_get(segment_of(st, slot)->live, slot->row))
        ++world->visibility_version;
    bit_set(segment_of(st, slot)->live, slot->row, !hidden);
    return NMO_OK;
}

/* Every object's arrays go in the storage's arena */
nmo_arena_t *nmo_world_storage_arena(nmo_world_t *world, nmo_object_id_t id)
{
    ws_storage_t *st = storage_of(world);
    return slot_of(st, id) != NULL && eng_ws_ensure_arena(world, st) == NMO_OK ? st->arena : NULL;
}

bool nmo_world_storage_reserve_name_buckets(nmo_world_t *world, uint32_t additional)
{
    return world != NULL && world->impl != NULL &&
           eng_ws_name_reserve(world, storage_of(world), additional);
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
    if (copy == NULL || !eng_ws_name_reserve(world, st, 1u) ||
        (node = eng_ws_alloc_name_node(world, st)) == NULL) {
        ws_free(world, copy);
        eng_ws_free_name_node(st, node);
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
        eng_ws_free_name_node(st, (ws_name_node_t *)staged->node);
        *staged = (nmo_world_staged_name_t){0};
        return;
    }
    if (record->name != NULL) eng_ws_name_remove(st, staged->id, record->name);
    drop_name(world, record);
    record->name = staged->copy;
    record->owns_name = staged->copy != NULL;
    if (staged->copy != NULL) {
        eng_ws_name_insert(st, (ws_name_node_t *)staged->node, staged->id,
                           ws_hash_name(staged->copy));
    } else {
        eng_ws_free_name_node(st, (ws_name_node_t *)staged->node);
    }
    *staged = (nmo_world_staged_name_t){0};
}

void nmo_world_storage_abort_name(nmo_world_t *world, nmo_world_staged_name_t *staged)
{
    if (staged == NULL) return;
    if (world != NULL && world->impl != NULL) {
        ws_free(world, staged->copy);
        eng_ws_free_name_node(storage_of(world), (ws_name_node_t *)staged->node);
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
        it->cursor[1] = id == 0; /* past the last ID there is */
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
