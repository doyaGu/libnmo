#include "../../engine_internal.h"

struct eng_param_snapshot {
    eng_paged_table_t slots, tags;
    size_t shared;
};

void eng_param_snapshot_release(eng_param_snapshot_t *image)
{
    if (!image) return;
    nmo_allocator_t heap = nmo_allocator_default();
    eng_page_image_clear(&image->slots);
    eng_page_image_clear(&image->tags);
    nmo_free(&heap, image);
}

size_t eng_param_snapshot_shared_pages(const eng_param_snapshot_t *image)
{
    return image->shared;
}

eng_param_snapshot_t *eng_param_snapshot_capture(const nmo_engine_t *engine,
                                                 const eng_param_snapshot_t *parent)
{
    if (!engine || engine->param_slots.count != engine->param_tags.count) return NULL;
    nmo_allocator_t heap = nmo_allocator_default();
    eng_param_snapshot_t *image = nmo_alloc_zeroed_array(&heap, 1, sizeof(*image),
                                                         _Alignof(eng_param_snapshot_t));
    if (!image) return NULL;
    if (!eng_page_image_capture(&image->slots, &engine->param_slots,
                                parent ? &parent->slots : NULL, &image->shared) ||
        !eng_page_image_capture(&image->tags, &engine->param_tags,
                                parent ? &parent->tags : NULL, &image->shared)) {
        eng_param_snapshot_release(image);
        return NULL;
    }
    return image;
}

bool eng_param_snapshot_fork(nmo_engine_t *owner, const eng_param_snapshot_t *image)
{
    if (!owner || !image || owner->runtime_region || owner->param_slots.pages ||
        owner->param_tags.pages) return false;
    eng_paged_table_t slots = {0}, tags = {0};
    /* Each inherited slot page detaches at most once. Reserve every pin
     * before publication so the barrier itself cannot fail to keep a borrow. */
    size_t count = image->slots.page_count;
    void **borrows = count ? nmo_alloc_zeroed_array(owner->world_allocator, count,
                                                     sizeof(void *), _Alignof(void *)) : NULL;
    if (count && !borrows) return false;
    if (!eng_page_image_fork(owner, &slots, &image->slots) ||
        !eng_page_image_fork(owner, &tags, &image->tags)) {
        nmo_free(owner->world_allocator, borrows);
        eng_paged_destroy(owner, &slots);
        eng_paged_destroy(owner, &tags);
        return false;
    }
    owner->param_borrows = borrows;
    owner->param_slots = slots;
    owner->param_tags = tags;
    return true;
}
