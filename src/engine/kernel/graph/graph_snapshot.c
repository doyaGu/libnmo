#include "../../engine_internal.h"
#include "graph_snapshot.h"
#include <string.h>

enum { COLUMN_COUNT = 7 };

struct eng_graph_snapshot {
    eng_paged_table_t columns[COLUMN_COUNT];
    size_t shared;
};

static eng_paged_table_t *column(eng_graph_hot_state_t *hot, size_t i)
{
    eng_paged_table_t *columns[COLUMN_COUNT] = {
        &hot->node_active_bits, &hot->node_wait_msg_bits, &hot->node_in_stack_bits,
        &hot->node_exec_last_bits, &hot->io_active_bits, &hot->link_delay_hot,
        &hot->node_executions_hot
    };
    return columns[i];
}

void eng_graph_snapshot_release(eng_graph_snapshot_t *image)
{
    if (!image) return;
    nmo_allocator_t heap = nmo_allocator_default();
    for (size_t i = 0; i < COLUMN_COUNT; ++i) {
        eng_paged_table_t *t = &image->columns[i];
        for (uint32_t j = 0; j < t->page_count; ++j) eng_shared_page_release(t->pages[j]);
        nmo_free(&heap, t->pages);
    }
    nmo_free(&heap, image);
}

size_t eng_graph_snapshot_shared_pages(const eng_graph_snapshot_t *image)
{
    return image->shared;
}

eng_graph_snapshot_t *eng_graph_snapshot_capture(const eng_graph_hot_state_t *hot,
                                                 const eng_graph_snapshot_t *parent)
{
    nmo_allocator_t heap = nmo_allocator_default();
    eng_graph_snapshot_t *image = nmo_alloc_zeroed_array(&heap, 1, sizeof(*image),
                                                          _Alignof(eng_graph_snapshot_t));
    if (!image) return NULL;
    eng_graph_hot_state_t view = *hot;
    for (size_t i = 0; i < COLUMN_COUNT; ++i) {
        const eng_paged_table_t *src = column(&view, i);
        const eng_paged_table_t *base = parent ? &parent->columns[i] : NULL;
        if (!src->page_count) continue;
        eng_paged_table_t *dst = &image->columns[i];
        dst->elem_size = src->elem_size;
        dst->page_shift = src->page_shift;
        dst->count = src->count;
        dst->pages = nmo_alloc_zeroed_array(&heap, src->page_count, sizeof(void *), _Alignof(void *));
        if (!dst->pages) goto fail;
        size_t bytes = (size_t)src->elem_size << src->page_shift;
        for (uint32_t j = 0; j < src->page_count; ++j) {
            void *page = NULL;
            if (src->page_shared && src->page_shared[j]) {
                page = src->pages[j];
            } else if (base && j < base->page_count && base->elem_size == src->elem_size &&
                       base->page_shift == src->page_shift &&
                       memcmp(src->pages[j], base->pages[j], bytes) == 0) {
                page = base->pages[j];
            }
            if (page) {
                if (!eng_shared_page_retain(page)) goto fail;
                ++image->shared;
            } else {
                page = eng_shared_page_new(src->pages[j], bytes);
                if (!page) goto fail;
            }
            dst->pages[dst->page_count++] = page;
        }
    }
    return image;
fail:
    eng_graph_snapshot_release(image);
    return NULL;
}

bool eng_graph_snapshot_fork(nmo_engine_t *owner, const eng_graph_snapshot_t *image,
                             eng_graph_hot_state_t *out)
{
    if (!owner || owner->runtime_region || !image || !out) return false;
    eng_graph_hot_state_t next = {0};
    for (size_t i = 0; i < COLUMN_COUNT; ++i) {
        if (column(out, i)->pages) goto fail;
        const eng_paged_table_t *src = &image->columns[i];
        if (!src->page_count) continue;
        eng_paged_table_t *dst = column(&next, i);
        dst->count = src->count;
        dst->elem_size = src->elem_size;
        dst->page_shift = src->page_shift;
        dst->page_cap = src->page_count;
        dst->pages = nmo_alloc_zeroed_array(owner->world_allocator, dst->page_cap,
                                             sizeof(void *), _Alignof(void *));
        dst->page_shared = nmo_alloc_zeroed_array(owner->world_allocator, dst->page_cap, 1, 1);
        if (!dst->pages || !dst->page_shared) goto fail;
        for (uint32_t j = 0; j < src->page_count; ++j) {
            if (!eng_shared_page_retain(src->pages[j])) goto fail;
            dst->page_shared[j] = 1;
            dst->pages[dst->page_count++] = src->pages[j];
        }
    }
    *out = next;
    return true;
fail:
    eng_hot_destroy(owner, &next);
    return false;
}
