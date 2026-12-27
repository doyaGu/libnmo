#ifndef ENG_KERNEL_OBJECT_PARAM_STORE_H
#define ENG_KERNEL_OBJECT_PARAM_STORE_H

#include "../world/store_abi.h"
#include <string.h>

typedef struct eng_param_hot_slot {
    _Alignas(16) uint8_t inline_bytes[16];
} eng_param_hot_slot_t;

#define ENG_PARAM_TAG_OVERFLOW 0xffu

/* Fixed-width values with no copy callbacks can be staged together. The caller
 * owns the source bytes through finish. No parameter graph edits in between. */
typedef struct eng_fixed_writes {
    eng_map_t visited;
    nmo_array_t writes;
    bool pending_values; /* Distinct sources must not alias before their values are known. */
} eng_fixed_writes_t;

bool eng_prepare_fixed_write(nmo_engine_t *engine, eng_fixed_writes_t *batch,
                             eng_param_t *param, const void *data, size_t size);
void eng_finish_fixed_writes(nmo_engine_t *engine, eng_fixed_writes_t *batch, bool commit);

#ifdef NMO_COW_ENABLED
/* One immutable page stores 32 scattered slots in first-write order. The
 * lookup directory is local to the receiver and never travels with it. */
enum { ENG_PARAM_GROUP = 32, ENG_PARAM_GROUPS = 64 };
typedef struct eng_param_group {
    eng_param_hot_slot_t values[ENG_PARAM_GROUP];
    uint32_t indices[ENG_PARAM_GROUP];
} eng_param_group_t;

typedef struct eng_param_batch {
    uint32_t count;
    eng_param_group_t *groups[];
} eng_param_batch_t;

typedef struct eng_param_delta {
    uint32_t limit, count;
    eng_param_group_t *pages[ENG_PARAM_GROUPS], *pinned[ENG_PARAM_GROUPS];
    bool shared[ENG_PARAM_GROUPS];
    /* 0 = untouched, UINT16_MAX = local until the next boundary. */
    uint16_t positions[];
} eng_param_delta_t;

eng_param_delta_t *eng_param_delta_open(uint32_t limit);
void *eng_param_delta_mut(nmo_engine_t *e, eng_param_delta_t *d, uint32_t i);
bool eng_param_delta_filter(nmo_engine_t *e, eng_param_delta_t *d, const uint8_t *widths, uint32_t count);
void eng_param_delta_drop(eng_param_delta_t *d);
void eng_param_delta_close(nmo_engine_t *e, bool materialize);
eng_param_batch_t *eng_param_delta_publish(eng_param_delta_t *d, size_t *cost);
void eng_param_batch_release(eng_param_batch_t *batch);
eng_param_delta_t *eng_param_delta_stage(const nmo_engine_t *e, const eng_param_batch_t *batch,
                                         const uint8_t *widths, const unsigned char *origin,
                                         const unsigned char *local);
static inline const eng_param_hot_slot_t *eng_param_delta_at(const eng_param_delta_t *d, uint32_t pos)
{
    return &d->pages[pos / ENG_PARAM_GROUP]->values[pos % ENG_PARAM_GROUP];
}
#endif

static inline const void *eng_param_slot_ro(const nmo_engine_t *engine, uint32_t i)
{
#ifdef NMO_COW_ENABLED
    const eng_param_delta_t *d = engine->param_delta;
    if (ENG_UNLIKELY(d && i < d->limit)) {
        uint16_t pos = d->positions[i];
        if (pos && pos != UINT16_MAX) return eng_param_delta_at(d, pos - 1u);
    }
#endif
    return eng_paged_at_ro(&engine->param_slots, i, ENG_HOT_PAGE_SHIFT, sizeof(eng_param_hot_slot_t));
}

static inline void *eng_param_slot_mut(nmo_engine_t *engine, uint32_t i)
{
    eng_vm_host_t *h = engine->vm_host;
    if (ENG_UNLIKELY(h && i < h->watched_count && h->watched[i])) {
        for (eng_vm_reader_t *r = h->watched[i]; r; r = r->next) *r->dirty = true;
    }
#ifdef NMO_COW_ENABLED
    if (ENG_UNLIKELY(engine->param_delta && i < engine->param_delta->limit))
        return eng_param_delta_mut(engine, engine->param_delta, i);
#endif
    return eng_paged_at_mut(engine, &engine->param_slots, i, ENG_HOT_PAGE_SHIFT, sizeof(eng_param_hot_slot_t));
}

/* Region payloads always belong to the same allocation domain as their
 * parameter. Heap worlds use the stable parameter ordinal instead. */
static inline bool eng_param_reserve_payloads(nmo_engine_t *engine, size_t count)
{
#ifdef NMO_HAS_CHECKPOINTS
    if (engine->runtime_region) return true;
#endif
    nmo_array_t *table = &engine->heap_payloads;
    if (count <= table->count) return true;
    if (!NMO_ARRAY_RESERVE(uint8_t *, table, count, engine->world_allocator)) return false;
    table->count = count;
    return true;
}

static inline uint8_t *eng_param_payload(const nmo_engine_t *engine, const eng_param_t *p)
{
    if (!p->slot_plus_one) return p->value.data;
    if (!p->value.payload) return NULL;
#ifdef NMO_HAS_CHECKPOINTS
    if (engine->runtime_region) return (uint8_t *)((uintptr_t)engine + p->value.payload);
#endif
    return NMO_ARRAY_DATA(uint8_t *, &engine->heap_payloads)[p->value.payload - 1u];
}

/* The caller has reserved the slot and transferred ownership of data. */
static inline void eng_param_take_payload(nmo_engine_t *engine, eng_param_t *p, uint8_t *data)
{
#ifdef NMO_COW_ENABLED
    p->value.reserved_bytes = 0;
#endif
    if (!p->slot_plus_one) {
        p->value.data = data;
        return;
    }
    if (!data) {
        p->value.payload = 0;
        return;
    }
#ifdef NMO_HAS_CHECKPOINTS
    if (engine->runtime_region) {
        p->value.payload = (uintptr_t)data - (uintptr_t)engine;
        return;
    }
#endif
    NMO_ARRAY_DATA(uint8_t *, &engine->heap_payloads)[p->slot_plus_one - 1u] = data;
    p->value.payload = p->slot_plus_one;
}

static inline eng_value_t eng_param_view(const nmo_engine_t *engine, const eng_param_t *param)
{
#ifdef NMO_COW_ENABLED
    if (!param->value.size && param->value.reserved_bytes) return (eng_value_t){0};
#endif
    const uint8_t *data = eng_param_payload(engine, param);
    if (!data && param->value.size && param->slot_plus_one)
        data = eng_param_slot_ro(engine, param->slot_plus_one - 1u);
    return (eng_value_t){data, param->value.size};
}

#define eng_param_value(engine, param) ((const eng_value_t[]){eng_param_view((engine), (param))})

static inline uint8_t *eng_param_bytes_mut(nmo_engine_t *engine, eng_param_t *param)
{
#ifdef NMO_COW_ENABLED
    if (!param->value.size && param->value.reserved_bytes) return NULL;
#endif
    if (!param->slot_plus_one || param->value.payload || !param->value.size)
        return eng_param_payload(engine, param);
    return eng_param_slot_mut(engine, param->slot_plus_one - 1u);
}

static inline bool eng_param_bool_byte(const nmo_engine_t *engine, const eng_param_t *param)
{
    return param && param->value.size && eng_param_view(engine, param).data[0] != 0;
}

static inline bool eng_param_reserve(nmo_engine_t *engine, size_t count)
{
    return count <= UINT32_MAX && eng_param_reserve_payloads(engine, count) &&
           eng_paged_reserve(engine, &engine->param_slots, count, sizeof(eng_param_hot_slot_t),
                             ENG_HOT_PAGE_SHIFT) &&
           eng_paged_reserve(engine, &engine->param_tags, count, 1, ENG_HOT_PAGE_SHIFT);
}

static inline uint8_t eng_param_size_tag(const nmo_engine_t *engine, eng_param_h h)
{
    return *(const uint8_t *)eng_paged_at_ro(&engine->param_tags, h.idx, ENG_HOT_PAGE_SHIFT, sizeof(uint8_t));
}

static inline void eng_param_set_tag(nmo_engine_t *engine, eng_param_h h, uint8_t tag)
{
    if (eng_param_size_tag(engine, h) == tag) return;
    uint8_t *dst = eng_paged_mut(engine, &engine->param_tags, h.idx);
    if (dst) *dst = tag;
}

/* Publish only after both tables have been reserved. A temporary transfers ownership. */
static inline void eng_param_bind(nmo_engine_t *engine, uint32_t index)
{
    eng_param_t *p = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[index];
    uint8_t *data = p->value.data;
    uint8_t tag = ENG_PARAM_TAG_OVERFLOW;
    if (!p->array_value && !p->deletion_shortcuts.value && p->value.size <= 16) {
        tag = (uint8_t)p->value.size;
        if (tag) {
            void *dst = eng_param_slot_mut(engine, index);
            if (!dst) return;
            memcpy(dst, data, tag);
            nmo_free(engine->world_allocator, data);
            data = NULL;
        }
    }
    p->slot_plus_one = index + 1;
    eng_param_take_payload(engine, p, data);
    eng_param_set_tag(engine, (eng_param_h){index}, tag);
}

static inline uint32_t eng_param_load_u32_fast(const nmo_engine_t *engine, eng_param_h h)
{
    uint32_t word;
    memcpy(&word, eng_param_slot_ro(engine, h.idx), sizeof(word));
    return word;
}

static inline void eng_param_store_u32_fast(nmo_engine_t *engine, eng_param_h h, uint32_t word)
{
    void *dst = eng_param_slot_mut(engine, h.idx);
    if (dst) memcpy(dst, &word, sizeof(word));
}

#ifdef NMO_COW_ENABLED
/* The matching cold parameter records and overflow buffers stay with the
 * caller. Only pointer-free bytes and their tags belong to this image. */
typedef struct eng_param_snapshot eng_param_snapshot_t;
eng_param_snapshot_t *eng_param_snapshot_capture(const nmo_engine_t *engine,
                                                 const eng_param_snapshot_t *parent);
void eng_param_release_borrows(nmo_engine_t *engine);
void eng_param_snapshot_release(eng_param_snapshot_t *image);
size_t eng_param_snapshot_shared_pages(const eng_param_snapshot_t *image);
bool eng_param_snapshot_fork(nmo_engine_t *owner, const eng_param_snapshot_t *image);
#endif
#endif
