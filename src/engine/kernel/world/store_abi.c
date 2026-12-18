#include "../../engine_internal.h"

#include <string.h>

#ifdef NMO_COW_ENABLED
#include <stdatomic.h>

/* One cache line per reference counter. No allocator or world pointer is
   embedded in a page. The final worker frees it on the process heap. */
typedef struct eng_shared_page {
    _Alignas(64) _Atomic uint32_t refs;
    _Alignas(64) unsigned char data[];
} eng_shared_page_t;

static eng_shared_page_t *page_header(void *data)
{
    return (eng_shared_page_t *)((unsigned char *)data - offsetof(eng_shared_page_t, data));
}

void *eng_shared_page_new(const void *data, size_t bytes)
{
    if (bytes > SIZE_MAX - sizeof(eng_shared_page_t)) return NULL;
    nmo_allocator_t heap = nmo_allocator_default();
    eng_shared_page_t *p = nmo_alloc(&heap, sizeof(*p) + bytes, _Alignof(eng_shared_page_t));
    if (!p) return NULL;
    atomic_init(&p->refs, 1);
    if (data) memcpy(p->data, data, bytes);
    else memset(p->data, 0, bytes);
    return p->data;
}

bool eng_shared_page_retain(void *data)
{
    eng_shared_page_t *p = page_header(data);
    uint32_t refs = atomic_load_explicit(&p->refs, memory_order_relaxed);
    do {
        if (refs == UINT32_MAX) return false;
    } while (!atomic_compare_exchange_weak_explicit(&p->refs, &refs, refs + 1,
                                                    memory_order_relaxed, memory_order_relaxed));
    return true;
}

void eng_shared_page_release(void *data)
{
    eng_shared_page_t *p = page_header(data);
    if (atomic_fetch_sub_explicit(&p->refs, 1, memory_order_acq_rel) == 1) {
        nmo_allocator_t heap = nmo_allocator_default();
        nmo_free(&heap, p);
    }
}

enum { VIEW_WRITABLE, VIEW_SHARED, VIEW_LOCAL_ARMED };

struct eng_page_view {
    eng_page_view_t *next;
    eng_paged_table_t *table;
    void **local;
    uint32_t count, touched;
    bool recording;
    void *pages[]; /* then first-write indices and one flag per page */
};

static uint32_t *view_indices(eng_page_view_t *v)
{
    return (uint32_t *)(v->pages + v->count);
}

static uint8_t *view_flags(eng_page_view_t *v)
{
    return (uint8_t *)(view_indices(v) + v->count);
}

static eng_page_view_t *view_for(eng_page_view_t **views, eng_paged_table_t *table)
{
    eng_page_view_t *v = *views;
    while (v && v->table != table) v = v->next;
    if (!v) {
        nmo_allocator_t heap = nmo_allocator_default();
        size_t n = table->page_count;
        const size_t stride = sizeof(void *) + sizeof(uint32_t) + 1;
        if (n > (SIZE_MAX - sizeof(*v)) / stride) return NULL;
        v = nmo_alloc(&heap, sizeof(*v) + n * stride, _Alignof(eng_page_view_t));
        if (!v) return NULL;
        v->recording = false;
        v->touched = 0;
        v->next = *views;
        v->table = table;
        v->local = table->pages;
        v->count = table->page_count;
        memcpy(v->pages, table->pages, n * sizeof(void *));
        memset(view_flags(v), 0, n);
        *views = v;
    }
    return v;
}

bool eng_page_view_stage(eng_page_view_t **views, eng_paged_table_t *table,
                         uint32_t page, void *shared)
{
    if (page >= table->page_count || table->page_shared) return false;
    eng_page_view_t *v = view_for(views, table);
    if (!v || view_flags(v)[page] || !eng_shared_page_retain(shared)) return false;
    view_indices(v)[v->touched++] = page;
    v->pages[page] = shared;
    view_flags(v)[page] = VIEW_SHARED;
    return true;
}

void eng_page_view_install(nmo_engine_t *engine, eng_page_view_t *views)
{
    engine->vm_host->page_view = views;
    for (eng_page_view_t *v = views; v; v = v->next) {
        v->table->pages = v->pages;
        v->table->page_shared = view_flags(v);
    }
}

void eng_page_view_cancel(eng_page_view_t *views)
{
    nmo_allocator_t heap = nmo_allocator_default();
    while (views) {
        eng_page_view_t *v = views;
        views = v->next;
        for (uint32_t k = 0; k < v->touched; ++k) {
            uint32_t i = view_indices(v)[k];
            if (v->pages[i] != v->local[i]) eng_shared_page_release(v->pages[i]);
        }
        nmo_free(&heap, v);
    }
}

static eng_page_view_t *table_view(const eng_paged_table_t *table)
{
    return (eng_page_view_t *)((unsigned char *)table->pages - offsetof(eng_page_view_t, pages));
}

void *eng_page_view_owned(const eng_paged_table_t *table, uint32_t page)
{
    if (!table->page_shared || page >= table->page_count) return NULL;
    eng_page_view_t *v = table_view(table);
    return v->pages[page] != v->local[page] ? v->pages[page] : NULL;
}

const uint32_t *eng_page_view_indices(const eng_paged_table_t *table, uint32_t *count)
{
    eng_page_view_t *v = table_view(table);
    *count = v->touched;
    return view_indices(v);
}

static void arm_view(eng_page_view_t *v)
{
    /* Shared pages need a new barrier after publication. Untouched
     * pages are still armed from the beginning of this advance. */
    for (uint32_t k = 0; k < v->touched; ++k) {
        const uint32_t i = view_indices(v)[k];
        /* A failed private allocation leaves the local page in the region
         * delta. Keep it writable so the directory never lists it twice. */
        if (v->pages[i] != v->local[i]) view_flags(v)[i] = VIEW_SHARED;
    }
}

void eng_page_view_begin(nmo_engine_t *engine, eng_paged_table_t **tables, size_t count)
{
    eng_page_view_t *views = engine->vm_host->page_view;
    for (size_t i = 0; i < count; ++i) {
        eng_paged_table_t *table = tables[i];
        if (!table->page_count) continue;
        eng_page_view_t *v = view_for(&views, table);
        if (!v || v->recording) continue;
        /* A receiver can mutate an imported page before the next advance.
         * Discard indices that have already detached to local storage. */
        uint32_t kept = 0;
        for (uint32_t k = 0; k < v->touched; ++k) {
            uint32_t j = view_indices(v)[k];
            if (v->pages[j] != v->local[j]) view_indices(v)[kept++] = j;
        }
        v->touched = kept;
        v->recording = true;
        memset(view_flags(v), VIEW_LOCAL_ARMED, v->count);
        arm_view(v);
    }
    eng_page_view_install(engine, views);
}

eng_page_view_t *eng_page_view_suspend(nmo_engine_t *engine)
{
    eng_page_view_t *views = engine->vm_host->page_view;
    for (eng_page_view_t *v = views; v; v = v->next) {
        eng_paged_table_t *t = v->table;
        if (t->pages != v->pages) continue;
        /* Re-arm before publishing. Continuing the sender must detach
         * even when a receiver has already released its packet. */
        arm_view(v);
        t->pages = v->local;
        t->page_shared = NULL;
    }
    engine->vm_host->page_view = NULL;
    return views;
}

void eng_page_view_close(nmo_engine_t *engine, bool materialize)
{
    eng_page_view_t *views = eng_page_view_suspend(engine);
    if (materialize && views) {
        ++engine->vm_host->page_materializations;
        for (eng_page_view_t *v = views; v; v = v->next) {
            size_t bytes = (size_t)v->table->elem_size << v->table->page_shift;
            for (uint32_t k = 0; k < v->touched; ++k) {
                uint32_t i = view_indices(v)[k];
                if (v->pages[i] != v->local[i]) memcpy(v->local[i], v->pages[i], bytes);
            }
        }
    }
    eng_page_view_cancel(views);
}

void eng_page_image_clear(eng_paged_table_t *t)
{
    nmo_allocator_t heap = nmo_allocator_default();
    for (uint32_t j = 0; j < t->page_count; ++j) eng_shared_page_release(t->pages[j]);
    nmo_free(&heap, t->pages);
    *t = (eng_paged_table_t){0};
}

bool eng_page_image_capture(eng_paged_table_t *dst, const eng_paged_table_t *src,
                            const eng_paged_table_t *base, size_t *shared)
{
    nmo_allocator_t heap = nmo_allocator_default();
    if (!src->page_count) return true;
    dst->elem_size = src->elem_size;
    dst->page_shift = src->page_shift;
    dst->count = src->count;
    dst->pages = nmo_alloc_zeroed_array(&heap, src->page_count, sizeof(void *), _Alignof(void *));
    if (!dst->pages) return false;
    size_t bytes = (size_t)src->elem_size << src->page_shift;
    for (uint32_t j = 0; j < src->page_count; ++j) {
        void *page = NULL;
        if (src->page_shared && src->page_shared[j] == VIEW_SHARED) {
            page = src->pages[j];
        } else if (base && j < base->page_count && base->elem_size == src->elem_size &&
                   base->page_shift == src->page_shift &&
                   memcmp(src->pages[j], base->pages[j], bytes) == 0) {
            page = base->pages[j];
        }
        if (page) {
            if (!eng_shared_page_retain(page)) return false;
            ++*shared;
        } else {
            page = eng_shared_page_new(src->pages[j], bytes);
            if (!page) return false;
        }
        dst->pages[dst->page_count++] = page;
    }
    return true;
}

bool eng_page_image_fork(nmo_engine_t *owner, eng_paged_table_t *dst,
                         const eng_paged_table_t *src)
{
    if (owner->runtime_region) return false;
    if (!src->page_count) return true;
    dst->count = src->count;
    dst->elem_size = src->elem_size;
    dst->page_shift = src->page_shift;
    dst->page_cap = src->page_count;
    dst->pages = nmo_alloc_zeroed_array(owner->world_allocator, dst->page_cap,
                                         sizeof(void *), _Alignof(void *));
    dst->page_shared = nmo_alloc_zeroed_array(owner->world_allocator, dst->page_cap, 1, 1);
    if (!dst->pages || !dst->page_shared) return false;
    for (uint32_t j = 0; j < src->page_count; ++j) {
        if (!eng_shared_page_retain(src->pages[j])) return false;
        dst->page_shared[j] = VIEW_SHARED;
        dst->pages[dst->page_count++] = src->pages[j];
    }
    return true;
}
#endif

bool eng_blob_bind(nmo_engine_t *engine, void *data, eng_blob_h *out)
{
    if (!data) {
        *out = (eng_blob_h){0};
        return true;
    }
#ifdef NMO_HAS_CHECKPOINTS
    uintptr_t offset = (uintptr_t)data - (uintptr_t)engine;
    if (engine->runtime_region && offset && offset < ENG_BLOB_INDIRECT) {
        out->value = (uint32_t)offset;
        return true;
    }
#endif
    nmo_array_t *table = &engine->indirect_blobs;
    uint32_t i;
    if (engine->free_blob) {
        i = engine->free_blob - 1u;
        engine->free_blob = NMO_ARRAY_DATA(eng_blob_entry_t, table)[i].next;
    } else {
        if (table->count >= ENG_BLOB_INDIRECT ||
            !NMO_ARRAY_RESERVE(eng_blob_entry_t, table, table->count + 1,
                               engine->world_allocator)) return false;
        i = (uint32_t)table->count++;
    }
    NMO_ARRAY_DATA(eng_blob_entry_t, table)[i].data = data;
    out->value = ENG_BLOB_INDIRECT | i;
    return true;
}

void eng_blob_drop(nmo_engine_t *engine, eng_blob_h handle)
{
    if (!handle.value) return;
    nmo_free(engine->world_allocator, eng_blob_resolve(engine, handle));
    if (handle.value & ENG_BLOB_INDIRECT) {
        uint32_t i = handle.value & ~ENG_BLOB_INDIRECT;
        NMO_ARRAY_DATA(eng_blob_entry_t, &engine->indirect_blobs)[i].next = engine->free_blob;
        engine->free_blob = i + 1u;
    }
}

bool eng_paged_reserve(nmo_engine_t *engine, eng_paged_table_t *tbl, size_t count,
                       uint16_t elem_size, uint16_t page_shift)
{
    if (count > UINT32_MAX) return false;
    if (count <= tbl->count) return true;
#ifdef NMO_COW_ENABLED
    if (engine->runtime_region && tbl->page_shared) eng_page_view_close(engine, true);
#endif
    tbl->elem_size = elem_size;
    tbl->page_shift = page_shift;
    uint32_t needed = 1u + (((uint32_t)count - 1u) >> page_shift);
    nmo_allocator_t *a = engine->world_allocator;
    if (needed > tbl->page_cap) {
        uint32_t cap = tbl->page_cap ? tbl->page_cap * 2u : 4u;
        if (cap < needed) cap = needed;
        void **pages = nmo_alloc_zeroed_array(a, cap, sizeof(void *), _Alignof(void *));
        if (!pages) return false;
        if (tbl->page_shared) {
            uint8_t *shared = nmo_alloc_zeroed_array(a, cap, 1, 1);
            if (!shared) {
                nmo_free(a, pages);
                return false;
            }
            memcpy(shared, tbl->page_shared, tbl->page_count);
            nmo_free(a, tbl->page_shared);
            tbl->page_shared = shared;
        }
        if (tbl->page_count) memcpy(pages, tbl->pages, tbl->page_count * sizeof(void *));
        nmo_free(a, tbl->pages);
        tbl->pages = pages;
        tbl->page_cap = cap;
    }
    while (tbl->page_count < needed) {
        void *page = nmo_alloc_zeroed_array(a, (size_t)1 << page_shift, elem_size, 16);
        if (!page) return false;
        tbl->pages[tbl->page_count++] = page;
    }
    tbl->count = (uint32_t)count;
    return true;
}

void *eng_paged_cow_clone_page(nmo_engine_t *engine, eng_paged_table_t *tbl, uint32_t page)
{
#ifdef NMO_COW_ENABLED
    if (engine->runtime_region) {
        eng_page_view_t *v = table_view(tbl);
        void *src = tbl->pages[page], *local = v->local[page];
        size_t bytes = (size_t)tbl->elem_size << tbl->page_shift;
        void *dst = v->recording ? eng_shared_page_new(src, bytes) : NULL;
        if (!dst) {
            dst = local;
            if (src != local) memcpy(dst, src, bytes);
        }
        if (src != local) eng_shared_page_release(src);
        else if (dst != local) view_indices(v)[v->touched++] = page;
        tbl->pages[page] = dst;
        tbl->page_shared[page] = VIEW_WRITABLE;
        return dst;
    }
#endif
    void *copy = nmo_alloc_zeroed_array(engine->world_allocator, (size_t)1 << tbl->page_shift,
                                        tbl->elem_size, 16);
    if (!copy) {
        engine->failed = true;
        return NULL;
    }
    memcpy(copy, tbl->pages[page], (size_t)tbl->elem_size << tbl->page_shift);
#ifdef NMO_COW_ENABLED
    if (tbl == &engine->param_slots && engine->param_borrows)
        engine->param_borrows[engine->param_borrow_count++] = tbl->pages[page];
    else
        eng_shared_page_release(tbl->pages[page]);
#endif
    tbl->pages[page] = copy;
    tbl->page_shared[page] = 0;
    return copy;
}

#ifdef NMO_COW_ENABLED
void eng_param_release_borrows(nmo_engine_t *engine)
{
    while (engine->param_borrow_count)
        eng_shared_page_release(engine->param_borrows[--engine->param_borrow_count]);
}
#endif

void eng_paged_destroy(nmo_engine_t *engine, eng_paged_table_t *tbl)
{
#ifdef NMO_COW_ENABLED
    if (engine->runtime_region && tbl->page_shared) eng_page_view_close(engine, true);
    if (tbl == &engine->param_slots && engine->param_borrows) {
        eng_param_release_borrows(engine);
        nmo_free(engine->world_allocator, engine->param_borrows);
        engine->param_borrows = NULL;
    }
#endif
    for (uint32_t p = 0; p < tbl->page_count; ++p)
        if (!tbl->page_shared || !tbl->page_shared[p])
            nmo_free(engine->world_allocator, tbl->pages[p]);
#ifdef NMO_COW_ENABLED
        else
            eng_shared_page_release(tbl->pages[p]);
#endif
    nmo_free(engine->world_allocator, tbl->pages);
    nmo_free(engine->world_allocator, tbl->page_shared);
    *tbl = (eng_paged_table_t){0};
}
