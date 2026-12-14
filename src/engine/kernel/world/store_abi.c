#include "../../engine_internal.h"

#include <string.h>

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
    tbl->pages[page] = copy;
    tbl->page_shared[page] = 0;
    return copy;
}

void eng_paged_destroy(nmo_engine_t *engine, eng_paged_table_t *tbl)
{
    for (uint32_t p = 0; p < tbl->page_count; ++p)
        if (!tbl->page_shared || !tbl->page_shared[p])
            nmo_free(engine->world_allocator, tbl->pages[p]);
    nmo_free(engine->world_allocator, tbl->pages);
    nmo_free(engine->world_allocator, tbl->page_shared);
    *tbl = (eng_paged_table_t){0};
}
