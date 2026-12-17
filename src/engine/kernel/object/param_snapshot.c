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
    if (engine->param_delta) {
        const eng_param_delta_t *d = engine->param_delta;
        /* The backing pages may be shared with the parent. Detach each
         * affected one before applying the live sparse overlay. */
        for (uint32_t pos = 0; pos < d->count; ++pos) {
            uint32_t i = d->pages[pos / ENG_PARAM_GROUP]->indices[pos % ENG_PARAM_GROUP];
            uint32_t j = i >> ENG_HOT_PAGE_SHIFT;
            if (parent && j < parent->slots.page_count &&
                image->slots.pages[j] == parent->slots.pages[j]) {
                void *page = eng_shared_page_new(image->slots.pages[j],
                                                ENG_HOT_PAGE_SIZE * sizeof(eng_param_hot_slot_t));
                if (!page) { eng_param_snapshot_release(image); return NULL; }
                eng_shared_page_release(image->slots.pages[j]);
                image->slots.pages[j] = page;
                --image->shared;
            }
            ((eng_param_hot_slot_t *)image->slots.pages[j])[i & ENG_HOT_PAGE_MASK] = *eng_param_delta_at(d, pos);
        }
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

static unsigned group_count(uint32_t count)
{
    return (count + ENG_PARAM_GROUP - 1u) / ENG_PARAM_GROUP;
}

eng_param_delta_t *eng_param_delta_open(uint32_t limit)
{
    if (!limit || limit > 131072u) return NULL;
    nmo_allocator_t heap = nmo_allocator_default();
    eng_param_delta_t *d = nmo_alloc_zeroed_array(&heap, 1, sizeof(*d) + limit * sizeof(uint16_t),
                                                   _Alignof(eng_param_delta_t));
    if (d) d->limit = limit;
    return d;
}

void eng_param_delta_drop(eng_param_delta_t *d)
{
    if (!d) return;
    for (unsigned i = 0; i < group_count(d->count); ++i) {
        eng_shared_page_release(d->pages[i]);
        if (d->pinned[i]) eng_shared_page_release(d->pinned[i]);
    }
    nmo_allocator_t heap = nmo_allocator_default();
    nmo_free(&heap, d);
}

void eng_param_delta_close(nmo_engine_t *e, bool materialize)
{
    eng_param_delta_t *d = e->param_delta;
    if (!d) return;
    e->param_delta = NULL;
    if (materialize) {
        ++e->vm_host->page_materializations;
        for (uint32_t pos = 0; pos < d->count; ++pos) {
            uint32_t i = d->pages[pos / ENG_PARAM_GROUP]->indices[pos % ENG_PARAM_GROUP];
            void *dst = eng_paged_mut(e, &e->param_slots, i);
            memcpy(dst, eng_param_delta_at(d, pos), sizeof(eng_param_hot_slot_t));
        }
    }
    eng_param_delta_drop(d);
}

void *eng_param_delta_mut(nmo_engine_t *e, eng_param_delta_t *d, uint32_t i)
{
    if (d->positions[i] == UINT16_MAX) return eng_paged_mut(e, &e->param_slots, i);
    const bool append = !d->positions[i];
    const uint32_t pos = append ? d->count : d->positions[i] - 1u;
    unsigned j = pos / ENG_PARAM_GROUP, k = pos % ENG_PARAM_GROUP;
    if (j == ENG_PARAM_GROUPS) return eng_paged_mut(e, &e->param_slots, i);
    if (d->shared[j]) {
        void *copy = eng_shared_page_new(d->pages[j], sizeof(eng_param_group_t));
        if (!copy) { e->failed = true; return NULL; }
        /* Preserve outstanding input borrows until the next boundary. */
        d->pinned[j] = d->pages[j];
        d->pages[j] = copy;
        d->shared[j] = false;
    } else if (!d->pages[j]) {
        d->pages[j] = eng_shared_page_new(NULL, sizeof(eng_param_group_t));
        if (!d->pages[j]) {
            d->positions[i] = UINT16_MAX;
            return eng_paged_mut(e, &e->param_slots, i);
        }
    }
    eng_param_group_t *g = d->pages[j];
    if (append) {
        memcpy(&g->values[k], eng_paged_ro(&e->param_slots, i), sizeof(g->values[k]));
        g->indices[k] = i;
        d->positions[i] = (uint16_t)++d->count;
    }
    return &g->values[k];
}

void eng_param_batch_release(eng_param_batch_t *batch)
{
    if (!batch) return;
    for (unsigned j = 0; j < group_count(batch->count); ++j)
        eng_shared_page_release(batch->groups[j]);
    nmo_allocator_t heap = nmo_allocator_default();
    nmo_free(&heap, batch);
}

eng_param_batch_t *eng_param_delta_publish(eng_param_delta_t *d, size_t *cost)
{
    const unsigned count = group_count(d->count);
    nmo_allocator_t heap = nmo_allocator_default();
    size_t bytes = sizeof(eng_param_batch_t) + count * sizeof(eng_param_group_t *);
    eng_param_batch_t *b = nmo_alloc(&heap, bytes, _Alignof(eng_param_batch_t));
    if (!b) return NULL;
    b->count = 0;
    for (unsigned j = 0; j < count; ++j) {
        if (!eng_shared_page_retain(d->pages[j])) {
            eng_param_batch_release(b);
            return NULL;
        }
        if (d->pinned[j]) eng_shared_page_release(d->pinned[j]);
        d->pinned[j] = NULL;
        d->shared[j] = true;
        b->groups[j] = d->pages[j];
        b->count += ENG_PARAM_GROUP;
    }
    b->count = d->count;
    *cost += bytes + count * (64 + sizeof(eng_param_group_t));
    return b;
}

eng_param_delta_t *eng_param_delta_stage(const nmo_engine_t *e, const eng_param_batch_t *batch,
                                         const uint8_t *widths, const unsigned char *origin,
                                         const unsigned char *local)
{
    if (!batch->count || batch->count > ENG_PARAM_GROUP * ENG_PARAM_GROUPS) return NULL;
    uint32_t limit = e->param_slots.count;
    eng_param_delta_t *d = eng_param_delta_open(limit);
    if (!d) return NULL;
    for (uint32_t pos = 0; pos < batch->count; ++pos) {
        unsigned j = pos / ENG_PARAM_GROUP, k = pos % ENG_PARAM_GROUP;
        uint32_t i = batch->groups[j]->indices[k];
        if (i >= limit || d->positions[i] || !widths[i] ||
            memcmp(local ? local + i * sizeof(eng_param_hot_slot_t) : eng_param_slot_ro(e, i),
                   origin + i * sizeof(eng_param_hot_slot_t),
                   sizeof(eng_param_hot_slot_t))) goto fail;
        if (!k) {
            if (!eng_shared_page_retain(batch->groups[j])) goto fail;
            d->pages[j] = batch->groups[j];
            d->shared[j] = true;
        }
        d->positions[i] = (uint16_t)++d->count;
    }
    return d;
fail:
    eng_param_delta_drop(d);
    return NULL;
}

/* The root declares which bytes of each inline slot may cross a worker
 * boundary. Return any exceptional write to the checked region, without
 * forcing all the other slots back into the field stream. */
bool eng_param_delta_filter(nmo_engine_t *e, eng_param_delta_t *d, const uint8_t *widths, uint32_t count)
{
    if (d->limit != count || !widths) return false;
    static const unsigned char zero[16] = {0};
    for (uint32_t pos = 0; pos < d->count;) {
        unsigned j = pos / ENG_PARAM_GROUP, k = pos % ENG_PARAM_GROUP;
        uint32_t i = d->pages[j]->indices[k];
        const unsigned char *value = d->pages[j]->values[k].inline_bytes;
        if (widths[i] && !memcmp(value + widths[i], zero, 16 - widths[i])) {
            ++pos;
            continue;
        }
        uint32_t last = d->count - 1u;
        unsigned tail = last / ENG_PARAM_GROUP;
        if (d->shared[j] || d->shared[tail]) return false;
        memcpy(eng_paged_mut(e, &e->param_slots, i), value, sizeof(eng_param_hot_slot_t));
        d->positions[i] = UINT16_MAX;
        if (pos != last) {
            uint32_t moved = d->pages[tail]->indices[last % ENG_PARAM_GROUP];
            d->pages[j]->indices[k] = moved;
            d->pages[j]->values[k] = *eng_param_delta_at(d, last);
            d->positions[moved] = (uint16_t)(pos + 1);
        }
        d->count = last;
        if (!(last % ENG_PARAM_GROUP)) {
            eng_shared_page_release(d->pages[tail]);
            d->pages[tail] = NULL;
            if (d->pinned[tail]) eng_shared_page_release(d->pinned[tail]);
            d->pinned[tail] = NULL;
        } else {
            d->pages[tail]->indices[last % ENG_PARAM_GROUP] = 0;
            d->pages[tail]->values[last % ENG_PARAM_GROUP] = (eng_param_hot_slot_t){0};
        }
    }
    return true;
}
