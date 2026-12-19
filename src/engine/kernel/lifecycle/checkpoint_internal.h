#ifndef ENG_KERNEL_LIFECYCLE_CHECKPOINT_INTERNAL_H
#define ENG_KERNEL_LIFECYCLE_CHECKPOINT_INTERNAL_H

/* Owner-local checkpoint representation, including the field indexes.
 * The portable transfer packet has a separate, address-independent layout. */
#include "../../engine_internal.h"
#include "region/nmo_memory_region_checkpoint.h"

enum { ENG_CHECKPOINT_INLINE_CAP = 8 };

typedef struct eng_checkpoint_provider_image {
    const eng_manager_desc_t *desc;
    const nmo_engine_checkpoint_provider_t *ops;
    void *image;
} eng_checkpoint_provider_image_t;

typedef struct eng_checkpoint_binding_entry {
    const eng_manager_desc_t *desc;
    const nmo_engine_checkpoint_provider_t *ops;
    void *provider;
} eng_checkpoint_binding_entry_t;

typedef struct eng_checkpoint_bindings {
    eng_checkpoint_binding_entry_t inline_entries[ENG_CHECKPOINT_INLINE_CAP];
    eng_checkpoint_binding_entry_t *entries;
    size_t count;
    size_t capacity;
    bool unsupported;
    bool quiescent;
    bool ready;
} eng_checkpoint_bindings_t;

#ifdef NMO_COW_ENABLED
/* Only pointer-free columns with fixed page geometry can be attached.
 * Inline values remain typed: custom parameter slots may hold pointers. */
enum { TRANSFER_COLUMNS = ENG_GRAPH_COLUMNS + 1 };

static void transfer_columns(nmo_engine_t *e, eng_paged_table_t **tables)
{
    eng_graph_columns(&e->hot, tables);
    tables[ENG_GRAPH_COLUMNS] = &e->param_tags;
}

static size_t column_bytes(size_t column)
{
    return column == ENG_GRAPH_COLUMNS ? ENG_HOT_PAGE_SIZE : ENG_GRAPH_PAGE_BYTES;
}

/* This index belongs to one full local root. It is never sent to a worker. */
typedef struct transfer_slot {
    const void *data;
    uint32_t extent, origin;
    bool binding, sample;
    uint8_t column;
    bool local;
    uint32_t page;
} transfer_slot_t;

typedef struct transfer_range {
    uintptr_t start;
    uint32_t ordinal, extent;
} transfer_range_t;

static void index_transfer_root(nmo_engine_t *engine, nmo_engine_checkpoint_t *image);
#endif

struct nmo_engine_checkpoint {
#ifdef NMO_COW_ENABLED
    struct copy_cache *copy_cache;
    struct field_dictionary *dictionary;
    const nmo_engine_checkpoint_t *basis;
    transfer_slot_t *slots;
    transfer_range_t *ranges;
    unsigned char *origin;
    size_t origin_size;
    uint32_t range_count, sample_count;
    uint32_t sample_slots[8];
    uint32_t column_first[TRANSFER_COLUMNS];
    uint32_t param_count;
    uint8_t *param_widths;
    uint64_t page_materializations;
    bool projected;
    uint32_t slot_count;
    uint64_t layout;
#endif
    size_t refs;
    size_t handle_bytes;
    nmo_allocator_t allocator;
    nmo_engine_checkpoint_t *root;
    uint32_t flags, type_version, operation_version;
    uint64_t topology_epoch; /* identity only, never imported into the host */
    eng_checkpoint_provider_image_t inline_provider;
    eng_checkpoint_provider_image_t *heap_providers;
    size_t provider_count;
    /* The managers' shared data (checkpoint_shared), retained */
    struct eng_checkpoint_share {
        /* The SDK adapter lives in the rollback region. Keep the static
         * descriptor identity and callbacks independently of its storage. */
        const void *identity;
        bool (*retain_shared)(void *data);
        void (*release_shared)(void *data);
        void (*shared_stats)(const void *data, const void *root, nmo_engine_checkpoint_stats_t *stats);
        void *data;
    } *shares;
    size_t share_count;
    nmo_engine_module_cache_t *module_cache;
    nmo_region_image_t *engine;
};

#endif
