#ifndef ENG_KERNEL_WORLD_STORE_ABI_H
#define ENG_KERNEL_WORLD_STORE_ABI_H

#include "engine/nmo_engine.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { uint32_t idx; } eng_node_h;
typedef struct { uint32_t idx; } eng_io_h;
typedef struct { uint32_t idx; } eng_link_h;
typedef struct { uint32_t idx; } eng_param_h;
typedef struct { uint32_t idx; } eng_op_h;
typedef struct { uint32_t idx; } eng_entity_h;

/* A nonzero region handle is the byte offset of an owned allocation from
 * the engine. Heap worlds and very large regions use a local side table. */
typedef struct { uint32_t value; } eng_blob_h;
#define ENG_BLOB_INDIRECT (UINT32_C(1) << 31)
typedef union eng_blob_entry {
    void *data;
    uint32_t next;
} eng_blob_entry_t;

bool eng_blob_bind(nmo_engine_t *engine, void *data, eng_blob_h *out);
void eng_blob_drop(nmo_engine_t *engine, eng_blob_h handle);

#define ENG_HANDLE_NULL UINT32_MAX

#ifndef ENG_HOT_PAGE_SHIFT
#  define ENG_HOT_PAGE_SHIFT 8u
#endif
#define ENG_HOT_PAGE_SIZE (1u << ENG_HOT_PAGE_SHIFT)
#define ENG_HOT_PAGE_MASK (ENG_HOT_PAGE_SIZE - 1u)

typedef struct eng_paged_table {
    void **pages;
    uint8_t *page_shared;
    uint32_t page_count;
    uint32_t page_cap;
    uint32_t count;
    uint16_t elem_size;
    uint16_t page_shift;
} eng_paged_table_t;

bool eng_paged_reserve(nmo_engine_t *engine, eng_paged_table_t *tbl, size_t count,
                       uint16_t elem_size, uint16_t page_shift);
void eng_paged_destroy(nmo_engine_t *engine, eng_paged_table_t *tbl);

#ifdef NMO_COW_ENABLED
/* Data starts after an isolated cache-line refcount. A NULL source creates
 * zeroed private bytes. Publish only after initialization is complete. */
void *eng_shared_page_new(const void *data, size_t bytes);
bool eng_shared_page_retain(void *data);
void eng_shared_page_release(void *data);

/* Temporary host directories over region-backed graph columns. Stage all
 * references before importing providers. No shared address enters an image. */
typedef struct eng_page_view eng_page_view_t;
bool eng_page_view_stage(eng_page_view_t **views, eng_paged_table_t *table,
                         uint32_t page, void *shared);
void eng_page_view_begin(nmo_engine_t *engine, eng_paged_table_t **tables, size_t count);
void eng_page_view_install(nmo_engine_t *engine, eng_page_view_t *views);
void eng_page_view_cancel(eng_page_view_t *views);
eng_page_view_t *eng_page_view_suspend(nmo_engine_t *engine);
const uint32_t *eng_page_view_indices(const eng_paged_table_t *table, uint32_t *count);
void *eng_page_view_owned(const eng_paged_table_t *table, uint32_t page);
void eng_page_view_close(nmo_engine_t *engine, bool materialize);

/* Zero-initialized destinations. On failure clear partial captures with
 * eng_page_image_clear and partial forks with eng_paged_destroy. */
void eng_page_image_clear(eng_paged_table_t *t);
bool eng_page_image_capture(eng_paged_table_t *dst, const eng_paged_table_t *src,
                            const eng_paged_table_t *base, size_t *shared);
bool eng_page_image_fork(nmo_engine_t *owner, eng_paged_table_t *dst,
                         const eng_paged_table_t *src);
#endif
void *eng_paged_cow_clone_page(nmo_engine_t *engine, eng_paged_table_t *tbl, uint32_t page_idx);

static inline const void *eng_paged_at_ro(const eng_paged_table_t *tbl, uint32_t idx,
                                          uint16_t shift, uint16_t stride)
{
    uint32_t page = idx >> shift;
    uint32_t off  = idx & ((1u << shift) - 1u);
    return (const uint8_t *)tbl->pages[page] + (size_t)off * stride;
}

#if defined(__GNUC__) || defined(__clang__)
#  define ENG_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#  define ENG_UNLIKELY(x) (x)
#endif

static inline void *eng_paged_at_mut(nmo_engine_t *engine, eng_paged_table_t *tbl, uint32_t idx,
                                     uint16_t shift, uint16_t stride)
{
    uint32_t page = idx >> shift;
    uint32_t off  = idx & ((1u << shift) - 1u);
    uint8_t *base = (uint8_t *)tbl->pages[page];
#if defined(NMO_COW_ENABLED) && NMO_COW_ENABLED
    if (ENG_UNLIKELY(tbl->page_shared != NULL && tbl->page_shared[page] != 0u)) {
        base = (uint8_t *)eng_paged_cow_clone_page(engine, tbl, page);
        if (!base) return NULL;
    }
#else
    (void)engine;
#endif
    return base + (size_t)off * stride;
}

static inline const void *eng_paged_ro(const eng_paged_table_t *tbl, uint32_t idx)
{
    return eng_paged_at_ro(tbl, idx, tbl->page_shift, tbl->elem_size);
}

static inline void *eng_paged_mut(nmo_engine_t *engine, eng_paged_table_t *tbl, uint32_t idx)
{
    return eng_paged_at_mut(engine, tbl, idx, tbl->page_shift, tbl->elem_size);
}

#endif
