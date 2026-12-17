#ifndef ENG_KERNEL_GRAPH_GRAPH_HOT_H
#define ENG_KERNEL_GRAPH_GRAPH_HOT_H

#include "../world/store_abi.h"
#include "object/nmo_object_enum_defs.h"

typedef struct eng_graph_hot_state {
    eng_paged_table_t node_active_bits;
    eng_paged_table_t node_wait_msg_bits;
    eng_paged_table_t node_in_stack_bits;
    eng_paged_table_t node_exec_last_bits;
    eng_paged_table_t io_active_bits;
    eng_paged_table_t link_delay_hot;
    eng_paged_table_t node_executions_hot;
} eng_graph_hot_state_t;

/* All seven transfer columns have the same page footprint. */
enum { ENG_BITMAP_PAGE_SHIFT = 6, ENG_GRAPH_COLUMNS = 7, ENG_GRAPH_PAGE_BYTES = 512 };
static inline void eng_graph_columns(eng_graph_hot_state_t *hot, eng_paged_table_t **columns)
{
    columns[0] = &hot->node_active_bits;
    columns[1] = &hot->node_wait_msg_bits;
    columns[2] = &hot->node_in_stack_bits;
    columns[3] = &hot->node_exec_last_bits;
    columns[4] = &hot->io_active_bits;
    columns[5] = &hot->link_delay_hot;
    columns[6] = &hot->node_executions_hot;
}

/* Each bitmap page holds 4096 flags in 64 words. */
static inline uint64_t eng_bitmap_word(const eng_paged_table_t *bits, uint32_t i)
{
    return *(const uint64_t *)eng_paged_at_ro(bits, i >> 6, ENG_BITMAP_PAGE_SHIFT, sizeof(uint64_t));
}

static inline bool eng_bit_get(const eng_paged_table_t *bits, uint32_t i)
{
    return (eng_bitmap_word(bits, i) >> (i & 63)) & 1u;
}

/* The mask addresses only the word containing i. */
static inline bool eng_bit_set_mask(nmo_engine_t *engine, eng_paged_table_t *bits, uint32_t i,
                                    uint64_t mask, bool on)
{
    uint64_t word = eng_bitmap_word(bits, i);
    uint64_t next = on ? word | mask : word & ~mask;
    if (word == next) return false;
    uint64_t *dst = eng_paged_at_mut(engine, bits, i >> 6, ENG_BITMAP_PAGE_SHIFT, sizeof(uint64_t));
    if (!dst) return false;
    *dst = next;
    return true;
}

static inline bool eng_bit_set(nmo_engine_t *engine, eng_paged_table_t *bits, uint32_t i, bool on)
{
    return eng_bit_set_mask(engine, bits, i, UINT64_C(1) << (i & 63), on);
}

static inline bool eng_hot_nodes(nmo_engine_t *engine, eng_graph_hot_state_t *hot, size_t count)
{
    size_t words = (count + 63u) >> 6;
    return eng_paged_reserve(engine, &hot->node_active_bits, words, sizeof(uint64_t), ENG_BITMAP_PAGE_SHIFT) &&
           eng_paged_reserve(engine, &hot->node_wait_msg_bits, words, sizeof(uint64_t), ENG_BITMAP_PAGE_SHIFT) &&
           eng_paged_reserve(engine, &hot->node_in_stack_bits, words, sizeof(uint64_t), ENG_BITMAP_PAGE_SHIFT) &&
           eng_paged_reserve(engine, &hot->node_exec_last_bits, words, sizeof(uint64_t), ENG_BITMAP_PAGE_SHIFT) &&
           eng_paged_reserve(engine, &hot->node_executions_hot, count, 8, ENG_BITMAP_PAGE_SHIFT);
}

static inline bool eng_hot_ios(nmo_engine_t *engine, eng_graph_hot_state_t *hot, size_t count)
{
    return eng_paged_reserve(engine, &hot->io_active_bits, (count + 63u) >> 6, sizeof(uint64_t), ENG_BITMAP_PAGE_SHIFT);
}

static inline void eng_hot_destroy(nmo_engine_t *engine, eng_graph_hot_state_t *hot)
{
    eng_paged_destroy(engine, &hot->node_active_bits);
    eng_paged_destroy(engine, &hot->node_wait_msg_bits);
    eng_paged_destroy(engine, &hot->node_in_stack_bits);
    eng_paged_destroy(engine, &hot->node_exec_last_bits);
    eng_paged_destroy(engine, &hot->io_active_bits);
    eng_paged_destroy(engine, &hot->link_delay_hot);
    eng_paged_destroy(engine, &hot->node_executions_hot);
}

#endif
