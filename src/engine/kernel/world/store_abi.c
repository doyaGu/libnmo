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
    memcpy(p->data, data, bytes);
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
#endif

bool eng_paged_reserve(nmo_engine_t *engine, eng_paged_table_t *tbl, size_t count,
                       uint16_t elem_size, uint16_t page_shift)
{
    if (count > UINT32_MAX) return false;
    if (count <= tbl->count) return true;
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
        void *page = nmo_alloc_zeroed_array(a, 1u << page_shift, elem_size, 16);
        if (!page) return false;
        tbl->pages[tbl->page_count++] = page;
    }
    tbl->count = (uint32_t)count;
    return true;
}

void *eng_paged_cow_clone_page(nmo_engine_t *engine, eng_paged_table_t *tbl, uint32_t page)
{
    void *copy = nmo_alloc_zeroed_array(engine->world_allocator, 1u << tbl->page_shift,
                                        tbl->elem_size, 16);
    if (!copy) {
        engine->failed = true;
        return NULL;
    }
    memcpy(copy, tbl->pages[page], (size_t)tbl->elem_size << tbl->page_shift);
#ifdef NMO_COW_ENABLED
    eng_shared_page_release(tbl->pages[page]);
#endif
    tbl->pages[page] = copy;
    tbl->page_shared[page] = 0;
    return copy;
}

void eng_paged_destroy(nmo_engine_t *engine, eng_paged_table_t *tbl)
{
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
