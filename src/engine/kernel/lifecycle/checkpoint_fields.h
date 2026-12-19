#ifndef ENG_KERNEL_LIFECYCLE_CHECKPOINT_FIELDS_H
#define ENG_KERNEL_LIFECYCLE_CHECKPOINT_FIELDS_H

#include <limits.h>
/* Portable indexed field packets. The publisher keeps a bounded dictionary
 * per sector, while each packet retains its own immutable page references.
 * No reader needs the dictionary or a predecessor packet. Full 512-byte
 * fields use their ordinal to select one lane of a 4 KiB page. Shorter
 * fields stay inline. Each XOR names a flat anchor, never another delta. */
#include <lz4/lz4.h>
#include <stdatomic.h>

enum { TRANSFER_FIELDS = 3072, TRANSFER_LIMIT = 524288 };
typedef struct transfer_record {
    uint32_t ordinal;
    uint32_t value; /* baseline byte offset, or provider key for bindings */
    /* In-process only. Each extent is at most 512 bytes, and a
     * nonempty slice begins strictly before the end of its extent. */
    uint32_t binding : 1, extent : 10, offset : 9, size : 10, occupied : 1, direct : 1;
} transfer_record_t;

typedef struct transfer_page {
    void *data;
    uint32_t ordinal, origin;
} transfer_page_t;

struct nmo_engine_transfer {
    uint64_t lineage, layout;
    uint32_t types, operations;
    size_t bytes, count, packed, raw;
    const nmo_engine_transfer_codec_t *codec;
    void *dynamics;
    unsigned char *origin;
    transfer_page_t *pages;
    size_t page_count;
    uint32_t param_count;
    eng_param_batch_t *params;
    copy_request_t *copy;
    struct field_overlay *overlay;
    struct field_anchor **anchors;
    size_t anchor_count;
    transfer_record_t records[];
};


enum { FIELD_BYTES = 512, FIELD_GROUP = 8, FIELD_CACHE = 512, FIELD_BLOCK = FIELD_GROUP * FIELD_BYTES };
typedef struct field_anchor {
    atomic_uint refs;
    uint32_t group;
    int size;
    unsigned char data[];
} field_anchor_t;
/* Decoded bytes are receiver-local scratch, bounded independently of the
 * number of published branches. A pin protects identity against reuse. */
enum { FIELD_VIEWS = 128 };
typedef struct field_view {
    field_anchor_t *anchor;
    unsigned char bytes[FIELD_BLOCK];
} field_view_t;
typedef struct field_dictionary {
    field_view_t *views[FIELD_VIEWS];
    /* Weak lookup into views. Slots never move. Recheck group and pin. */
    field_view_t *imported[FIELD_CACHE];
    field_anchor_t *pages[FIELD_CACHE];
} field_dictionary_t;

/* These objects outlive the producer. Use the same host allocator as the
 * enclosing transfer, never a worker's rollback arena. */
static void fields_free(void *data)
{
    nmo_allocator_t heap = nmo_allocator_default();
    nmo_free(&heap, data);
}

static void fields_release(field_anchor_t *a)
{
    if (a && atomic_fetch_sub_explicit(&a->refs, 1, memory_order_acq_rel) == 1) fields_free(a);
}

static bool fields_pin(field_anchor_t *a)
{
    unsigned refs = atomic_load_explicit(&a->refs, memory_order_relaxed);
    do {
        if (refs == UINT_MAX) return false;
    } while (!atomic_compare_exchange_weak_explicit(&a->refs, &refs, refs + 1,
                                                     memory_order_relaxed, memory_order_relaxed));
    return true;
}

static void fields_forget(field_dictionary_t *d, nmo_allocator_t *allocator)
{
    if (!d) return;
    for (size_t i = 0; i < FIELD_CACHE; ++i) fields_release(d->pages[i]);
    for (size_t i = 0; i < FIELD_VIEWS; ++i) {
        if (!d->views[i]) continue;
        fields_release(d->views[i]->anchor);
        nmo_free(allocator, d->views[i]);
    }
}

static void fields_drop(nmo_engine_transfer_t *t)
{
    for (size_t i = 0; i < t->anchor_count; ++i) fields_release(t->anchors[i]);
    fields_free(t->anchors);
}

static bool fields_decode(const field_anchor_t *a, unsigned char *buf)
{
    return LZ4_decompress_safe((const char *)a->data, (char *)buf, a->size, FIELD_BLOCK) == FIELD_BLOCK;
}

static bool fields_group(nmo_engine_transfer_t *t, field_dictionary_t *dict, size_t start, size_t end,
                         const nmo_region_field_t *fields, unsigned char **next, size_t *cost)
{
    uint32_t group = t->records[start].ordinal / FIELD_GROUP;
    /* Forward a foreign immutable page directly when the new branch kept
     * these lanes intact. A layout match alone never proves byte equality. */
    field_view_t *view = dict->imported[group % FIELD_CACHE];
    if (view && view->anchor && view->anchor->group == group) {
        size_t i = start;
        while (i < end) {
            size_t at = (t->records[i].ordinal % FIELD_GROUP) * FIELD_BYTES;
            if (memcmp(fields[i].data, view->bytes + at, FIELD_BYTES)) break;
            ++i;
        }
        if (i == end && fields_pin(view->anchor)) {
            t->anchors[t->anchor_count++] = view->anchor;
            for (i = start; i < end; ++i) t->records[i].direct = 1;
            return true;
        }
    }
    field_anchor_t **slot = &dict->pages[group % FIELD_CACHE];
    field_anchor_t *a = *slot;
    unsigned char scratch[FIELD_BLOCK];
    const unsigned char *page = view && view->anchor == a ? view->bytes : scratch;
    bool same[FIELD_GROUP] = {false};
    bool match = a && a->group == group && (page != scratch || fields_decode(a, scratch));
    if (match) {
        /* Refresh when at least a quarter of the bytes differ. */
        size_t diff = 0;
        for (size_t i = start; i < end; ++i) {
            const unsigned char *b = page + (t->records[i].ordinal % FIELD_GROUP) * FIELD_BYTES;
            const unsigned char *src = fields[i].data;
            if (!memcmp(src, b, FIELD_BYTES)) {
                same[i - start] = true;
                continue;
            }
            for (size_t k = 0; k < FIELD_BYTES; ++k) diff += (size_t)(src[k] != b[k]);
        }
        match = diff < (end - start) * 128;
    }
    if (!match) {
        memset(scratch, 0, sizeof(scratch));
        for (size_t i = start; i < end; ++i)
            memcpy(scratch + (t->records[i].ordinal % FIELD_GROUP) * FIELD_BYTES,
                   fields[i].data, FIELD_BYTES);
        char compressed[LZ4_COMPRESSBOUND(FIELD_BLOCK)];
        int n = LZ4_compress_default((const char *)scratch, compressed, FIELD_BLOCK, sizeof(compressed));
        if (!n) return false;
        nmo_allocator_t heap = nmo_allocator_default();
        a = nmo_alloc(&heap, sizeof(*a) + (size_t)n, _Alignof(field_anchor_t));
        if (!a) return false;
        atomic_init(&a->refs, 1);
        a->group = group;
        a->size = n;
        memcpy(a->data, compressed, (size_t)n);
        *cost += nmo_platform_aligned_heap_bytes(a, sizeof(*a) + (size_t)n, _Alignof(field_anchor_t));
    } else if (!fields_pin(a)) return false;
    t->anchors[t->anchor_count++] = a;
    for (size_t i = start; i < end; ++i) {
        /* Direct fields are fully covered by the retained immutable page.
         * They contribute no bytes to the residual stream. */
        if (!match || same[i - start]) {
            t->records[i].direct = 1;
            continue;
        }
        const unsigned char *b = page + (t->records[i].ordinal % FIELD_GROUP) * FIELD_BYTES;
        const unsigned char *src = fields[i].data;
        for (size_t k = 0; k < FIELD_BYTES; ++k) (*next)[k] = src[k] ^ b[k];
        *next += FIELD_BYTES;
    }
    return true;
}

static size_t field_end(const nmo_engine_transfer_t *t, size_t i)
{
    uint32_t group = t->records[i].ordinal / FIELD_GROUP;
    size_t j = i + 1;
    while (j < t->count && t->records[j].size == FIELD_BYTES &&
           t->records[j].ordinal > t->records[j - 1].ordinal &&
           t->records[j].ordinal / FIELD_GROUP == group) ++j;
    return j;
}

_Static_assert(sizeof(transfer_record_t) == 12, "three transfer columns");
static nmo_engine_transfer_t *fields_pack(nmo_engine_transfer_t *t, field_dictionary_t *dict,
                                           const nmo_region_field_t *fields, size_t *total)
{
    if (!dict) return NULL;
    size_t count = t->count, dirs = count * sizeof(transfer_record_t), raw = dirs + t->bytes;
    nmo_allocator_t heap = nmo_allocator_default();
    unsigned char *working = nmo_alloc(&heap, 2 * raw, 1);
    if (!working) return NULL;
    size_t groups = 0;
    for (size_t i = 0; i < count;) {
        if (t->records[i].size != FIELD_BYTES) { ++i; continue; }
        ++groups;
        i = field_end(t, i);
    }
    t->anchors = nmo_alloc_zeroed_array(&heap, groups + 1, sizeof(*t->anchors), _Alignof(field_anchor_t *));
    if (!t->anchors) { fields_free(working); return NULL; }
    size_t cost = nmo_platform_aligned_heap_bytes(t->anchors, (groups + 1) * sizeof(*t->anchors),
                                                   _Alignof(field_anchor_t *));
    unsigned char *next = working + dirs;
    for (size_t i = 0; i < count;) {
        if (t->records[i].size != FIELD_BYTES) {
            size_t n = t->records[i].size;
            if (t->records[i].binding) memset(next, 0, n);
            else memcpy(next, fields[i].data, n);
            next += n;
            ++i;
            continue;
        }
        size_t end = field_end(t, i);
        if (!fields_group(t, dict, i, end, fields, &next, &cost)) goto fail;
        i = end;
    }
    /* Delta-code ordinal, origin and extent columns separately. */
    uint32_t prev[3] = {0};
    for (size_t i = 0; i < count; ++i) {
        uint32_t words[3];
        memcpy(words, t->records + i, sizeof(words));
        for (size_t k = 0; k < 3; ++k) {
            uint32_t diff = words[k] - prev[k];
            memcpy(working + 4 * (k * count + i), &diff, 4);
            prev[k] = words[k];
        }
    }
    size_t residual = (size_t)(next - working);
    int n = LZ4_compress_default((const char *)working, (char *)working + raw,
                                 (int)residual, (int)raw);
    if (!n || (size_t)n + cost >= raw) goto fail;
    nmo_engine_transfer_t *small = nmo_alloc(&heap, sizeof(*t) + (size_t)n, _Alignof(nmo_engine_transfer_t));
    if (!small) goto fail;
    *small = *t;
    small->packed = (size_t)n;
    small->raw = residual;
    memcpy(small->records, working + raw, (size_t)n);
    /* Publish new anchors only after committing to this representation.
     * A failed or unprofitable attempt leaves the cache untouched. */
    for (size_t i = 0; i < t->anchor_count; ++i) {
        field_anchor_t *a = t->anchors[i];
        field_anchor_t **slot = &dict->pages[a->group % FIELD_CACHE];
        if (*slot == a || !fields_pin(a)) continue;
        fields_release(*slot);
        *slot = a;
    }
    *total = *total - raw + (size_t)n + cost;
    fields_free(working);
    return small;
fail:
    for (size_t i = 0; i < count; ++i) t->records[i].direct = 0;
    fields_drop(t);
    t->anchor_count = 0;
    t->anchors = NULL;
    fields_free(working);
    return NULL;
}

static nmo_engine_transfer_t *fields_unpack(const nmo_engine_transfer_t *t)
{
    size_t count = t->count, dirs = count * sizeof(transfer_record_t);
    if (count > TRANSFER_FIELDS || t->bytes > TRANSFER_LIMIT || t->raw < dirs || t->raw > dirs + t->bytes ||
        t->packed >= dirs + t->bytes) return NULL;
    nmo_allocator_t heap = nmo_allocator_default();
    nmo_engine_transfer_t *v = nmo_alloc(&heap, sizeof(*v) + dirs + t->bytes, _Alignof(nmo_engine_transfer_t));
    if (!v) return NULL;
    *v = *t;
    v->packed = 0;
    if (LZ4_decompress_safe((const char *)t->records, (char *)v->records, (int)t->packed,
                            (int)t->raw) != (int)t->raw) goto fail;
    uint32_t words[3] = {0}, cols[3][TRANSFER_FIELDS];
    for (size_t k = 0; k < 3; ++k)
        memcpy(cols[k], (unsigned char *)v->records + 4 * k * count, 4 * count);
    for (size_t i = 0; i < count; ++i) {
        for (size_t k = 0; k < 3; ++k) words[k] += cols[k][i];
        memcpy(v->records + i, words, sizeof(words));
    }
    return v;
fail:
    fields_free(v);
    return NULL;
}

/* One slot per group in this import, never evict a page still borrowed by
 * an earlier field. Overflow pages use the unused tail of the unpack buffer. */
static bool fields_stage(const nmo_engine_checkpoint_t *root, nmo_engine_transfer_t *v,
                         void **sources)
{
    unsigned char *data = (unsigned char *)(v->records + v->count);
    size_t residual = v->raw - v->count * sizeof(*v->records);
    size_t idx = 0, used = 0, tail = residual;
    nmo_allocator_t allocator = root->allocator;
    for (size_t i = 0; i < v->count;) {
        if (v->records[i].size != FIELD_BYTES) {
            size_t n = v->records[i].size;
            if (v->records[i].direct || n > residual - used) return false;
            sources[i++] = data + used;
            used += n;
            continue;
        }
        size_t end = field_end(v, i);
        if (idx >= v->anchor_count) return false;
        field_anchor_t *a = v->anchors[idx];
        if (a->group != v->records[i].ordinal / FIELD_GROUP) return false;
        field_view_t *view = NULL;
        if (root->dictionary && idx < FIELD_VIEWS) {
            field_view_t **slot = &root->dictionary->views[idx];
            if (!*slot)
                *slot = nmo_alloc_zeroed_array(&allocator, 1, sizeof(**slot), _Alignof(field_view_t));
            view = *slot;
        }
        ++idx;
        unsigned char scratch[FIELD_BLOCK];
        unsigned char *page = view ? view->bytes : scratch;
        if (!view || view->anchor != a) {
            if (view) {
                fields_release(view->anchor);
                view->anchor = NULL;
            }
            if (!fields_decode(a, page)) return false;
            if (view) {
                if (!fields_pin(a)) return false;
                view->anchor = a;
            }
        }
        if (view) root->dictionary->imported[a->group % FIELD_CACHE] = view;
        for (; i < end; ++i) {
            unsigned char *b = page + (v->records[i].ordinal % FIELD_GROUP) * FIELD_BYTES;
            if (!v->records[i].direct) {
                if (FIELD_BYTES > residual - used) return false;
                sources[i] = data + used;
                for (size_t k = 0; k < FIELD_BYTES; ++k) data[used + k] ^= b[k];
                used += FIELD_BYTES;
            } else if (view) {
                sources[i] = b;
            } else {
                if (FIELD_BYTES > v->bytes - tail) return false;
                sources[i] = memcpy(data + tail, b, FIELD_BYTES);
                tail += FIELD_BYTES;
            }
        }
    }
    return idx == v->anchor_count && used == residual;
}

/* Large published images may still have many sparse graph and parameter
 * pages. Store their pointer-free bytes together, keeping the page directory
 * for validation. Rebuild temporary pins before touching the live world. */
typedef struct field_overlay {
    uint32_t params;
    int raw, packed;
    unsigned char block[];
} field_overlay_t;

static void fields_compact_overlay(nmo_engine_transfer_t *t, const nmo_engine_checkpoint_t *basis,
                                   size_t *total)
{
    size_t bytes = 0;
    for (size_t i = 0; i < t->page_count; ++i)
        bytes += basis->slots[t->pages[i].ordinal - 1].extent;
    uint32_t params = t->params ? t->params->count : 0;
    size_t groups = (params + ENG_PARAM_GROUP - 1) / ENG_PARAM_GROUP;
    bytes += groups * sizeof(eng_param_group_t);
    if (bytes < 4096) return;
    nmo_allocator_t heap = nmo_allocator_default();
    unsigned char *buf = nmo_alloc(&heap, bytes * 2, 1);
    if (!buf) return;
    unsigned char *next = buf;
    for (size_t i = 0; i < t->page_count; ++i) {
        size_t n = basis->slots[t->pages[i].ordinal - 1].extent;
        memcpy(next, t->pages[i].data, n);
        next += n;
    }
    for (size_t i = 0; i < groups; ++i) {
        memcpy(next, t->params->groups[i], sizeof(eng_param_group_t));
        next += sizeof(eng_param_group_t);
    }
    int n = LZ4_compress_default((const char *)buf, (char *)buf + bytes, (int)bytes, (int)bytes);
    field_overlay_t *pack = n ? nmo_alloc(&heap, sizeof(*pack) + (size_t)n,
                                             _Alignof(field_overlay_t)) : NULL;
    if (pack) {
        pack->raw = (int)bytes;
        pack->packed = n;
        pack->params = params;
        memcpy(pack->block, buf + bytes, (size_t)n);
        for (size_t i = 0; i < t->page_count; ++i) {
            eng_shared_page_release(t->pages[i].data);
            t->pages[i].data = NULL;
        }
        if (params) {
            *total -= sizeof(eng_param_batch_t) + groups * sizeof(eng_param_group_t *);
            eng_param_batch_release(t->params);
            t->params = NULL;
        }
        t->overlay = pack;
        *total -= bytes + 64 * (groups + t->page_count);
        *total += nmo_platform_aligned_heap_bytes(pack, sizeof(*pack) + (size_t)n, _Alignof(field_overlay_t));
    }
    fields_free(buf);
}

static void fields_drop_overlay(nmo_engine_transfer_t *t)
{
    if (t->pages)
        for (size_t i = 0; i < t->page_count; ++i)
            if (t->pages[i].data) eng_shared_page_release(t->pages[i].data);
    fields_free(t->pages);
    eng_param_batch_release(t->params);
}

static bool fields_expand_overlay(nmo_engine_transfer_t *v, const nmo_engine_transfer_t *t,
                                  const nmo_engine_checkpoint_t *basis)
{
    const field_overlay_t *pack = t->overlay;
    v->pages = NULL;
    v->params = NULL;
    if (!basis->slots || pack->params > ENG_PARAM_GROUPS * ENG_PARAM_GROUP ||
        pack->raw <= 0 || pack->raw > TRANSFER_LIMIT + ENG_PARAM_GROUPS * (int)sizeof(eng_param_group_t))
        return false;
    nmo_allocator_t heap = nmo_allocator_default();
    unsigned char *buf = nmo_alloc(&heap, (size_t)pack->raw, 1);
    if (!buf) return false;
    bool ok = false;
    if (LZ4_decompress_safe((const char *)pack->block, (char *)buf, pack->packed,
                            pack->raw) != pack->raw) goto done;
    size_t pos = 0;
    if (t->page_count) {
        v->pages = nmo_alloc_zeroed_array(&heap, t->page_count, sizeof(*v->pages),
                                          _Alignof(transfer_page_t));
        if (!v->pages) goto done;
    }
    for (size_t i = 0; i < t->page_count; ++i) {
        transfer_page_t p = t->pages[i];
        if (!p.ordinal || p.ordinal > basis->slot_count) goto done;
        size_t n = basis->slots[p.ordinal - 1].extent;
        if (n > (size_t)pack->raw - pos) goto done;
        p.data = eng_shared_page_new(buf + pos, n);
        if (!p.data) goto done;
        v->pages[i] = p;
        pos += n;
    }
    size_t groups = (pack->params + ENG_PARAM_GROUP - 1) / ENG_PARAM_GROUP;
    if (groups * sizeof(eng_param_group_t) != (size_t)pack->raw - pos) goto done;
    if (groups) {
        v->params = nmo_alloc(&heap, sizeof(eng_param_batch_t) + groups * sizeof(eng_param_group_t *),
                              _Alignof(eng_param_batch_t));
        if (!v->params) goto done;
        v->params->count = 0;
        for (size_t i = 0; i < groups; ++i) {
            v->params->groups[i] = eng_shared_page_new(buf + pos, sizeof(eng_param_group_t));
            if (!v->params->groups[i]) goto done;
            pos += sizeof(eng_param_group_t);
            v->params->count += ENG_PARAM_GROUP;
        }
        v->params->count = pack->params;
    }
    ok = true;
done:
    fields_free(buf);
    return ok;
}


#endif
