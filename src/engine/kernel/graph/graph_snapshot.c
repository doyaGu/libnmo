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
        eng_page_image_clear(&image->columns[i]);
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
        if (!eng_page_image_capture(&image->columns[i], src, base, &image->shared)) goto fail;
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
        if (!eng_page_image_fork(owner, column(&next, i), &image->columns[i])) goto fail;
    }
    *out = next;
    return true;
fail:
    eng_hot_destroy(owner, &next);
    return false;
}
