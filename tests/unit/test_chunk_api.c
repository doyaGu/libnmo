/**
 * @file test_chunk_api.c
 * @brief Table-driven and fixture-backed unit tests for high-level chunk API
 */

#include "../test_framework.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_chunk_context.h"
#include "format/nmo_chunk.h"
#include "core/nmo_arena.h"
#include "core/nmo_allocator.h"
#include <limits.h>
#include <string.h>

#define ARR_LEN(a) (sizeof(a) / sizeof((a)[0]))

/* ============================================================================
 * Shared Helpers & OOM Fixture
 * ============================================================================ */

typedef struct {
    size_t allocation_count;
    size_t allowed_allocations;
} fail_alloc_state_t;

static void *fail_alloc(void *user_data, size_t size, size_t alignment) {
    fail_alloc_state_t *st = (fail_alloc_state_t *)user_data;
    if (st->allocation_count >= st->allowed_allocations) return NULL;
    st->allocation_count++;
    nmo_allocator_t def = nmo_allocator_default();
    return nmo_alloc(&def, size, alignment);
}

static void fail_free(void *user_data, void *ptr) {
    (void)user_data;
    nmo_allocator_t def = nmo_allocator_default();
    nmo_free(&def, ptr);
}

typedef struct {
    fail_alloc_state_t state;
    nmo_allocator_t allocator;
    nmo_arena_t *arena;
    nmo_chunk_t *chunk;
} oom_ctx_t;

static nmo_chunk_t *make_write_chunk(nmo_arena_t *arena, const uint32_t *dwords, size_t count) {
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    if (!chunk || nmo_chunk_start_write(chunk) != NMO_OK) return NULL;
    for (size_t i = 0; i < count; ++i) {
        if (nmo_chunk_write_dword(chunk, dwords[i]) != NMO_OK) return NULL;
    }
    return chunk;
}

static nmo_chunk_t *make_read_chunk(nmo_arena_t *arena, const uint32_t *dwords, size_t count) {
    nmo_chunk_t *chunk = make_write_chunk(arena, dwords, count);
    if (!chunk) return NULL;
    nmo_chunk_close(chunk);
    if (nmo_chunk_start_read(chunk) != NMO_OK) return NULL;
    return chunk;
}

static void oom_ctx_init(oom_ctx_t *ctx) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->state.allowed_allocations = (size_t)-1;
    ctx->allocator = nmo_allocator_custom(fail_alloc, fail_free, &ctx->state);
    ctx->arena = nmo_arena_create(&ctx->allocator, 256);
    ASSERT_NOT_NULL(ctx->arena);
    ctx->chunk = nmo_chunk_create(ctx->arena);
    ASSERT_NOT_NULL(ctx->chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(ctx->chunk));
}

static void oom_ctx_arm(oom_ctx_t *ctx, bool drain_block) {
    if (drain_block && nmo_arena_block_available(ctx->arena) > 0) {
        ASSERT_NOT_NULL(nmo_arena_alloc(ctx->arena, nmo_arena_block_available(ctx->arena), 1));
    }
    ctx->state.allowed_allocations = ctx->state.allocation_count;
}

static void oom_ctx_dispose(oom_ctx_t *ctx) {
    if (ctx->arena) nmo_arena_destroy(ctx->arena);
    ctx->arena = NULL;
    ctx->chunk = NULL;
}

static nmo_arena_t *g_arena = NULL;

static void setup_arena(void) {
    g_arena = nmo_arena_create(NULL, 1024 * 32);
    ASSERT_NOT_NULL(g_arena);
}

static void teardown_arena(void) {
    if (g_arena) {
        nmo_arena_destroy(g_arena);
        g_arena = NULL;
    }
}

/* ============================================================================
 * Primitives, Strings, Buffers, GUIDs
 * ============================================================================ */

TEST(chunk_api, primitives_string_buffer_and_guid_roundtrip) {
    /* Primitives */
    nmo_chunk_t *c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_byte(c, 0x42));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_word(c, 0x1234));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(c, 42));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, 0xDEADBEEFu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(c, 3.14f));
    nmo_chunk_close(c);

    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    uint8_t b = 0; uint16_t w = 0; int32_t i = 0; uint32_t d = 0; float f = 0.0f;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_byte(c, &b));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_word(c, &w));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(c, &i));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(c, &d));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_float(c, &f));
    ASSERT_EQ(0x42, b);
    ASSERT_EQ(0x1234, w);
    ASSERT_EQ(42, i);
    ASSERT_EQ(0xDEADBEEFu, d);
    ASSERT_IN_RANGE_FLOAT(f, 3.13f, 3.15f, 0.01f);

    /* Strings: non-empty, empty "", NULL, trailing */
    c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(c, "Hello, World!"));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(c, ""));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(c, NULL));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(c, "Test"));
    nmo_chunk_close(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    char *s1 = NULL, *s2 = NULL, *s3 = (char *)1, *s4 = NULL;
    ASSERT_EQ(13u, nmo_chunk_read_string(c, &s1));
    ASSERT_STR_EQ("Hello, World!", s1);
    ASSERT_EQ(0u, nmo_chunk_read_string(c, &s2));
    ASSERT_NOT_NULL(s2);
    ASSERT_EQ('\0', s2[0]);
    ASSERT_EQ(0u, nmo_chunk_read_string(c, &s3));
    ASSERT_NULL(s3);
    ASSERT_EQ(4u, nmo_chunk_read_string(c, &s4));
    ASSERT_STR_EQ("Test", s4);

    /* Buffers */
    const uint8_t data[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(c, data, sizeof(data)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(c, NULL, 0));
    nmo_chunk_close(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    void *buf1 = NULL, *buf2 = (void *)1;
    size_t sz1 = 0, sz2 = 99;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_buffer(c, &buf1, &sz1));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_buffer(c, &buf2, &sz2));
    ASSERT_EQ(sizeof(data), sz1);
    ASSERT_MEM_EQ(data, buf1, sz1);
    ASSERT_EQ(0u, sz2);
    ASSERT_NULL(buf2);

    /* GUIDs */
    const nmo_guid_t guids[] = { {0x12345678u, 0x9ABCDEF0u}, {0xDEADBEEFu, 0xCAFEBABEu} };
    c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    for (size_t k = 0; k < ARR_LEN(guids); ++k) ASSERT_EQ(NMO_OK, nmo_chunk_write_guid(c, guids[k]));
    nmo_chunk_close(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    for (size_t k = 0; k < ARR_LEN(guids); ++k) {
        nmo_guid_t g = {0, 0};
        ASSERT_EQ(NMO_OK, nmo_chunk_read_guid(c, &g));
        ASSERT_EQ(guids[k].d1, g.d1);
        ASSERT_EQ(guids[k].d2, g.d2);
    }
}

TEST(chunk_api, string_and_buffer_error_paths_are_atomic) {
    /* Truncated string payload keeps position */
    const uint32_t trunc_hdr[] = {8u, 0xAABBCCDDu};
    nmo_chunk_t *c = make_read_chunk(g_arena, trunc_hdr, ARR_LEN(trunc_hdr));
    ASSERT_NOT_NULL(c);
    char *sout = (char *)1;
    ASSERT_EQ(0u, nmo_chunk_read_string(c, &sout));
    ASSERT_NULL(sout);
    ASSERT_EQ(0u, nmo_chunk_get_position(c));

    /* Unterminated string rejected atomically */
    const uint32_t unterm[] = {4u, 0x44434241u};
    c = make_read_chunk(g_arena, unterm, ARR_LEN(unterm));
    ASSERT_NOT_NULL(c);
    sout = (char *)1;
    size_t slen = 123u;
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_chunk_read_string_checked(c, &sout, &slen));
    ASSERT_NULL(sout);
    ASSERT_EQ(0u, slen);
    ASSERT_EQ(0u, nmo_chunk_get_position(c));

    /* String terminator bounded by declared payload (0..5) */
    for (size_t term = 0u; term <= 5u; ++term) {
        uint8_t payload[5] = {'A', 'B', 'C', 'D', 'E'};
        if (term < sizeof(payload)) payload[term] = 0;
        c = make_write_chunk(g_arena, NULL, 0);
        ASSERT_NOT_NULL(c);
        ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer(c, payload, sizeof(payload)));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, 0xCAFEBABEu));
        nmo_chunk_close(c);
        ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
        char *text = (char *)(uintptr_t)1u;
        size_t length = 123u;
        ASSERT_EQ(term < sizeof(payload) ? NMO_OK : NMO_ERR_INVALID_FORMAT,
                  nmo_chunk_read_string_checked(c, &text, &length));
        if (term < sizeof(payload)) {
            ASSERT_NOT_NULL(text);
            ASSERT_EQ(term, length);
            ASSERT_EQ(length, strlen(text));
            ASSERT_MEM_EQ(payload, text, sizeof(payload));
            uint32_t next = 0u;
            ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(c, &next));
            ASSERT_EQ(0xCAFEBABEu, next);
        } else {
            ASSERT_NULL(text);
            ASSERT_EQ(0u, length);
            ASSERT_EQ(0u, nmo_chunk_get_position(c));
        }
    }

    /* Truncated buffer payload */
    c = make_read_chunk(g_arena, trunc_hdr, ARR_LEN(trunc_hdr));
    ASSERT_NOT_NULL(c);
    void *bout = (void *)1;
    size_t bsz = 123u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_chunk_read_buffer(c, &bout, &bsz));
    ASSERT_EQ(0u, nmo_chunk_get_position(c));
    ASSERT_NULL(bout);
    ASSERT_EQ(0u, bsz);

    /* Buffer fill into undersized caller buffer keeps position */
    const uint32_t two_words[] = {8u, 0xAABBCCDDu, 0x11223344u};
    c = make_read_chunk(g_arena, two_words, ARR_LEN(two_words));
    ASSERT_NOT_NULL(c);
    uint8_t short_buffer[4];
    ASSERT_EQ(0u, nmo_chunk_read_and_fill_buffer(c, short_buffer, sizeof(short_buffer)));
    ASSERT_EQ(0u, nmo_chunk_get_position(c));

    /* NULL data with nonzero size and SIZE_MAX overflow rejected atomically */
    const uint32_t marker[] = {0x12345678u};
    c = make_write_chunk(g_arena, marker, 1);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_buffer(c, NULL, 16));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_buffer_no_size(c, NULL, 4));
    const uint8_t byte = 0xAAu;
#if SIZE_MAX > UINT32_MAX
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_buffer(c, &byte, SIZE_MAX));
#endif
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_buffer_no_size(c, &byte, SIZE_MAX));
    ASSERT_EQ(1u, nmo_chunk_get_position(c));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(c));
}

/* ============================================================================
 * Object IDs & Object Sequences
 * ============================================================================ */

TEST(chunk_api, object_ids_and_sequences) {
    /* Object ID tracking & readback */
    nmo_chunk_t *c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(c, 999));
    const nmo_object_id_t ids_in[] = {0u, 100u, 200u, 100u};
    for (size_t k = 0; k < ARR_LEN(ids_in); ++k) ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(c, ids_in[k]));
    nmo_chunk_close(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    int32_t v = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(c, &v));
    ASSERT_EQ(999, v);
    for (size_t k = 0; k < ARR_LEN(ids_in); ++k) {
        nmo_object_id_t got = 999u;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &got));
        ASSERT_EQ(ids_in[k], got);
    }

    /* Object sequence roundtrip */
    c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_start(c, 3));
    const nmo_object_id_t seq_in[] = {10u, 20u, 30u};
    for (size_t k = 0; k < ARR_LEN(seq_in); ++k) ASSERT_EQ(NMO_OK, nmo_chunk_write_object_sequence_item(c, seq_in[k]));
    nmo_chunk_close(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    size_t count = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_sequence_start(c, &count));
    ASSERT_EQ(3u, count);
    for (size_t k = 0; k < count; ++k) {
        nmo_object_id_t got = 0;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &got));
        ASSERT_EQ(seq_in[k], got);
    }

    /* Truncated object_id clears outputs */
    c = make_read_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    nmo_object_id_t id = 123u, raw_id = 456u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_chunk_read_object_id(c, &id));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, id);
    ASSERT_EQ(0u, nmo_chunk_get_position(c));
    id = 789u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_chunk_read_object_id_preserve(c, &raw_id, &id));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, raw_id);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, id);
    ASSERT_EQ(0u, nmo_chunk_get_position(c));

    /* Negative count and truncated sequence items */
    const uint32_t neg_seq[] = {(uint32_t)-1};
    const uint32_t short_seq[] = {2u, 10u};
    const struct { const uint32_t *words; size_t len; nmo_status_t err; } seq_err[] = {
        { neg_seq, 1u, NMO_ERR_INVALID_FORMAT },
        { short_seq, 2u, NMO_ERR_TRUNCATED_CHUNK },
    };
    for (size_t k = 0; k < ARR_LEN(seq_err); ++k) {
        c = make_read_chunk(g_arena, seq_err[k].words, seq_err[k].len);
        ASSERT_NOT_NULL(c);
        count = 123u;
        ASSERT_EQ(seq_err[k].err, nmo_chunk_read_object_sequence_start(c, &count));
        ASSERT_EQ(0u, count);
        ASSERT_EQ(0u, nmo_chunk_get_position(c));
    }

    /* Unencodable sequence count rejected atomically */
    const uint32_t marker[] = {0x12345678u};
    c = make_write_chunk(g_arena, marker, 1);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_chunk_write_object_sequence_start(c, (size_t)INT32_MAX + 1u));
    ASSERT_EQ(1u, nmo_chunk_get_position(c));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(c));
    ASSERT_EQ(0u, nmo_chunk_get_id_count(c));
}

/* ============================================================================
 * Navigation, Reserve/Patch, Direct Buffer Access, check_size, Auto-Expand
 * ============================================================================ */

TEST(chunk_api, navigation_bounds_and_auto_expand) {
    /* Navigation: skip & goto */
    nmo_chunk_t *c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    for (int i = 0; i < 10; ++i) ASSERT_EQ(NMO_OK, nmo_chunk_write_int(c, i * 10));
    nmo_chunk_close(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    int32_t val = -1;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(c, &val));
    ASSERT_EQ(0, val);
    ASSERT_EQ(1u, nmo_chunk_get_position(c));
    ASSERT_EQ(NMO_OK, nmo_chunk_skip(c, 2));
    ASSERT_EQ(3u, nmo_chunk_get_position(c));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(c, &val));
    ASSERT_EQ(30, val);
    ASSERT_EQ(NMO_OK, nmo_chunk_goto(c, 7));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(c, &val));
    ASSERT_EQ(70, val);

    /* Read bounds & remaining/end reporting */
    c = nmo_chunk_create(g_arena);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(0u, nmo_chunk_get_remaining(c));
    ASSERT_TRUE(nmo_chunk_is_at_end(c));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(c));
    ASSERT_EQ(NMO_OK, nmo_chunk_skip(c, 0u));
    ASSERT_EQ(0u, nmo_chunk_get_position(c));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, 10u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, 20u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, 30u));
    ASSERT_EQ(NMO_ERR_INVALID_OFFSET, nmo_chunk_goto(c, 4u));
    ASSERT_EQ(3u, nmo_chunk_get_position(c));
    ASSERT_EQ(NMO_OK, nmo_chunk_goto(c, 1u));
    ASSERT_EQ(1u, nmo_chunk_get_position(c));
    ASSERT_EQ(NMO_OK, nmo_chunk_goto(c, 3u));
    nmo_chunk_close(c);

    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    ASSERT_EQ(3u, nmo_chunk_get_remaining(c));
    ASSERT_FALSE(nmo_chunk_is_at_end(c));
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_chunk_skip(c, 4u));
    ASSERT_EQ(0u, nmo_chunk_get_position(c));
    ASSERT_EQ(NMO_ERR_INVALID_OFFSET, nmo_chunk_goto(c, 4u));
    ASSERT_EQ(NMO_OK, nmo_chunk_skip(c, 3u));
    ASSERT_EQ(0u, nmo_chunk_get_remaining(c));
    ASSERT_TRUE(nmo_chunk_is_at_end(c));

    /* check_size rounding & overflow rejection */
    c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    nmo_chunk_parser_state_t *st = nmo_chunk_get_parser_state(c);
    ASSERT_NOT_NULL(st);
    ASSERT_EQ(NMO_OK, nmo_chunk_check_size(c, 1));
    ASSERT_TRUE(st->data_size >= 1u);
#if SIZE_MAX > UINT32_MAX
    const size_t orig_sz = st->data_size;
    st->current_pos = UINT32_MAX;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_check_size(c, sizeof(uint32_t)));
    ASSERT_EQ((size_t)UINT32_MAX, st->current_pos);
    ASSERT_EQ(orig_sz, st->data_size);
    ASSERT_EQ(0u, c->data.count);
#endif
    st->current_pos = SIZE_MAX - 1u;
    ASSERT_EQ(NMO_ERR_INVALID_OFFSET, nmo_chunk_check_size(c, 8));
    ASSERT_EQ(SIZE_MAX - 1u, st->current_pos);

    /* Auto-expand (1000 ints) */
    c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    for (int i = 0; i < 1000; ++i) ASSERT_EQ(NMO_OK, nmo_chunk_write_int(c, i));
    nmo_chunk_close(c);
    ASSERT_EQ(4000u, nmo_chunk_get_data_size(c));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    for (int i = 0; i < 1000; ++i) {
        ASSERT_EQ(NMO_OK, nmo_chunk_read_int(c, &val));
        ASSERT_EQ(i, val);
    }
}

TEST(chunk_api, reserve_patch_and_direct_buffer_access) {
    nmo_chunk_t *chunk = make_write_chunk(g_arena, NULL, 0);
    nmo_chunk_t *other = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(chunk);
    ASSERT_NOT_NULL(other);

    nmo_chunk_patch_token_t u32_tok = NMO_CHUNK_PATCH_TOKEN_INVALID;
    nmo_chunk_patch_token_t u64_tok = NMO_CHUNK_PATCH_TOKEN_INVALID;
    nmo_chunk_patch_token_t span_tok = NMO_CHUNK_PATCH_TOKEN_INVALID;
    ASSERT_EQ(NMO_OK, nmo_chunk_reserve_u32(chunk, &u32_tok));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0xAABBCCDDu));
    ASSERT_EQ(NMO_OK, nmo_chunk_reserve_u64(chunk, &u64_tok));
    ASSERT_EQ(NMO_OK, nmo_chunk_reserve_dwords(chunk, 3u, &span_tok));
    ASSERT_EQ(7u, nmo_chunk_get_position(chunk));

    const uint32_t span[] = {1u, 2u, 3u};
    ASSERT_EQ(NMO_OK, nmo_chunk_patch_u32(chunk, u32_tok, 0x11223344u));
    ASSERT_EQ(NMO_OK, nmo_chunk_patch_u64(chunk, u64_tok, UINT64_C(0x5566778899AABBCC)));
    ASSERT_EQ(NMO_OK, nmo_chunk_patch_dwords(chunk, span_tok, span, 3u));
    ASSERT_EQ(7u, nmo_chunk_get_position(chunk));

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_patch_u32(other, u32_tok, 0u));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_patch_u64(chunk, u32_tok, 0u));
#if SIZE_MAX > UINT32_MAX
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_chunk_patch_dwords(chunk, span_tok, span, SIZE_MAX / sizeof(uint32_t) + 1u));
#endif
    ASSERT_EQ(0u, nmo_chunk_get_position(other));

    const uint32_t expected[] = {0x11223344u, 0xAABBCCDDu, 0x99AABBCCu, 0x55667788u, 1u, 2u, 3u};
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(chunk));
    for (size_t i = 0; i < ARR_LEN(expected); ++i) {
        uint32_t v = 0;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(chunk, &v));
        ASSERT_EQ(expected[i], v);
    }

    /* Direct write & bounded read lock */
    nmo_chunk_t *dc = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(dc);
    uint32_t *wptr = (uint32_t *)(uintptr_t)1u;
    ASSERT_EQ(NMO_OK, nmo_chunk_lock_write_buffer(dc, 3u, &wptr));
    ASSERT_NOT_NULL(wptr);
    wptr[0] = 10u; wptr[1] = 20u; wptr[2] = 30u;
    ASSERT_EQ(3u, nmo_chunk_get_position(dc));
    ASSERT_EQ(12u, nmo_chunk_get_data_size(dc));

    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(dc));
    const uint32_t *rptr = (const uint32_t *)(uintptr_t)1u;
    ASSERT_EQ(NMO_OK, nmo_chunk_lock_read_buffer(dc, 2u, &rptr));
    ASSERT_NOT_NULL(rptr);
    ASSERT_EQ(10u, rptr[0]);
    ASSERT_EQ(20u, rptr[1]);
    ASSERT_EQ(0u, nmo_chunk_get_position(dc));
    ASSERT_EQ(NMO_OK, nmo_chunk_skip(dc, 2u));

    rptr = (const uint32_t *)(uintptr_t)1u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_chunk_lock_read_buffer(dc, 2u, &rptr));
    ASSERT_NULL(rptr);
    ASSERT_EQ(2u, nmo_chunk_get_position(dc));
}

/* ============================================================================
 * 16-bit Little-Endian Formats
 * ============================================================================ */

TEST(chunk_api, special_16bit_formats_and_failures) {
    nmo_chunk_t *c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    const uint32_t dwords[] = {0x00010002u, 0xDEADBEEFu, 0xF00DFACEu};
    const uint16_t words[] = {0u, 10u, 0xABCDu, 0xFFFFu};
    const uint8_t odd_buf[] = {0x34u, 0x12u, 0x78u, 0x56u, 0x9Au};
    const uint16_t arr[] = {0x1234u, 0x5678u, 0xABCDu, 0xEF01u};

    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword_array_as_words(c, dwords, ARR_LEN(dwords)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer_no_size_lendian16(c, words, ARR_LEN(words)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_buffer_lendian16(c, odd_buf, sizeof(odd_buf)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_array_lendian16(c, arr, ARR_LEN(arr), sizeof(arr[0])));
    ASSERT_EQ(13u, nmo_chunk_get_position(c));

    const uint32_t *encoded = NMO_ARENA_ARRAY_DATA(uint32_t, &c->data);
    for (size_t i = 0; i < ARR_LEN(dwords); ++i) ASSERT_EQ(dwords[i], encoded[i]);

    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    uint32_t dec_d[3] = {0}; uint16_t dec_w[4] = {0}; uint8_t dec_b[sizeof(odd_buf)] = {0};
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword_array_as_words(c, dec_d, ARR_LEN(dec_d)));
    ASSERT_MEM_EQ(dwords, dec_d, sizeof(dwords));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_buffer_no_size_lendian16(c, dec_w, ARR_LEN(dec_w)));
    ASSERT_MEM_EQ(words, dec_w, sizeof(words));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_buffer_lendian16(c, dec_b, sizeof(dec_b)));
    ASSERT_MEM_EQ(odd_buf, dec_b, sizeof(odd_buf));
    void *dec_a = NULL; size_t dec_cnt = 0, dec_es = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_array_lendian16(c, &dec_a, &dec_cnt, &dec_es));
    ASSERT_EQ(ARR_LEN(arr), dec_cnt);
    ASSERT_EQ(sizeof(arr[0]), dec_es);
    ASSERT_MEM_EQ(arr, dec_a, sizeof(arr));
    ASSERT_TRUE(nmo_chunk_is_at_end(c));

    /* Atomic failures */
    c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword_as_words(c, 0x12345678u));
    const size_t wpos = nmo_chunk_get_position(c);
    const uint32_t v = 0u;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_dword_array_as_words(c, &v, SIZE_MAX));
    ASSERT_EQ(wpos, nmo_chunk_get_position(c));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_buffer_lendian16(c, &v, SIZE_MAX));
    ASSERT_EQ(wpos, nmo_chunk_get_position(c));

    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    uint32_t out_d[2] = {0x11111111u, 0x22222222u};
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_chunk_read_dword_array_as_words(c, out_d, 2u));
    ASSERT_EQ(0u, nmo_chunk_get_position(c));
    ASSERT_EQ(0x11111111u, out_d[0]);
    ASSERT_EQ(0x22222222u, out_d[1]);

    uint16_t out_w[3] = {1u, 2u, 3u};
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_chunk_read_buffer_no_size_lendian16(c, out_w, 3u));
    ASSERT_EQ(0u, nmo_chunk_get_position(c));
    ASSERT_EQ(1u, out_w[0]); ASSERT_EQ(2u, out_w[1]); ASSERT_EQ(3u, out_w[2]);
}

/* ============================================================================
 * Identifiers
 * ============================================================================ */

TEST(chunk_api, identifiers_seek_validation_and_eof) {
    /* Basic seek + EOF */
    nmo_chunk_t *c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(c, 0xAAAAu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(c, 20));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(c, 30));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(c, 0xBBBBu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(c, 40));
    nmo_chunk_close(c);

    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    int32_t val = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(c, 0xAAAAu));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(c, &val));
    ASSERT_EQ(20, val);
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(c, 0xBBBBu));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(c, &val));
    ASSERT_EQ(40, val);
    uint32_t id = 0;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_chunk_read_identifier(c, &id));
    ASSERT_NE(NMO_OK, nmo_chunk_seek_identifier(c, 0xCCCCu));

    /* Payload size reporting & invalid link atomicity */
    c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(c, 0x1000u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, 100u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, 200u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(c, 0x2000u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, 300u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(c, 0x3000u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, 400u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, 500u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, 600u));
    nmo_chunk_close(c);

    size_t sec_sz = 99u;
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(c, 0x1000u, &sec_sz));
    ASSERT_EQ(2u, sec_sz);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    const struct { uint32_t id; size_t sz; } secs[] = {{0x1000u, 2u}, {0x2000u, 1u}, {0x3000u, 3u}};
    for (size_t i = 0; i < ARR_LEN(secs); ++i) {
        sec_sz = 99u;
        ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier_with_size(c, secs[i].id, &sec_sz));
        ASSERT_EQ(secs[i].sz, sec_sz);
    }

    const size_t pos_b = nmo_chunk_get_position(c);
    const size_t prev_b = nmo_chunk_get_parser_state(c)->prev_identifier_pos;
    sec_sz = 99u;
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_chunk_seek_identifier_with_size(c, 0x4000u, &sec_sz));
    ASSERT_EQ(0u, sec_sz);
    ASSERT_EQ(pos_b, nmo_chunk_get_position(c));
    ASSERT_EQ(prev_b, nmo_chunk_get_parser_state(c)->prev_identifier_pos);

    /* Corrupt link -> invalid format, position preserved */
    uint32_t *raw = NMO_ARENA_ARRAY_DATA(uint32_t, &c->data);
    raw[1] = 1u;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    sec_sz = 99u;
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_chunk_seek_identifier_with_size(c, 0x1000u, &sec_sz));
    ASSERT_EQ(0u, sec_sz);
    ASSERT_EQ(0u, nmo_chunk_get_position(c));
    ASSERT_EQ(0u, nmo_chunk_get_parser_state(c)->prev_identifier_pos);

    raw[1] = (uint32_t)c->data.count;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_chunk_seek_identifier(c, 0x1000u));
    ASSERT_EQ(0u, nmo_chunk_get_position(c));
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_chunk_seek_identifier(c, 0x2000u));
    ASSERT_EQ(0u, nmo_chunk_get_position(c));

    /* Write validation atomicity */
    c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(c, 0xAAAAu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(c, 1234));
    nmo_chunk_parser_state_t *st = nmo_chunk_get_parser_state(c);
    raw = NMO_ARENA_ARRAY_DATA(uint32_t, &c->data);
    ASSERT_EQ(3u, c->data.count);
    ASSERT_EQ(0u, raw[1]);
    const size_t valid_pos = st->current_pos, valid_prev = st->prev_identifier_pos;
    st->current_pos = (size_t)UINT32_MAX - 1u;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_identifier(c, 0xBBBBu));
    ASSERT_EQ((size_t)UINT32_MAX - 1u, st->current_pos);
    ASSERT_EQ(valid_prev, st->prev_identifier_pos);
    ASSERT_EQ(3u, c->data.count);
    ASSERT_EQ(0u, raw[1]);
    st->current_pos = valid_pos;
    st->prev_identifier_pos = c->data.count - 1u;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_chunk_write_identifier(c, 0xBBBBu));
    ASSERT_EQ(valid_pos, st->current_pos);
    ASSERT_EQ(c->data.count - 1u, st->prev_identifier_pos);
    ASSERT_EQ(3u, c->data.count);
    ASSERT_EQ(0u, raw[1]);
}

/* ============================================================================
 * Manager Sequences & Sub-Chunks
 * ============================================================================ */

TEST(chunk_api, manager_sequences_and_sub_chunks) {
    /* Manager sequence roundtrip */
    nmo_chunk_t *c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(c);
    const nmo_guid_t mgr_guid = {0x12345678u, 0x9ABCDEF0u};
    const uint32_t entries[] = {0xAABBCCDDu, 0x11223344u, 0x55667788u};
    ASSERT_EQ(NMO_OK, nmo_chunk_start_manager_sequence(c, mgr_guid, 3));
    for (size_t i = 0; i < ARR_LEN(entries); ++i) ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, entries[i]));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    nmo_guid_t rg = {0, 0}; size_t cnt = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_manager_read_sequence(c, &rg, &cnt));
    ASSERT_EQ(mgr_guid.d1, rg.d1);
    ASSERT_EQ(mgr_guid.d2, rg.d2);
    ASSERT_EQ(3u, cnt);
    for (size_t i = 0; i < ARR_LEN(entries); ++i) {
        uint32_t v = 0;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(c, &v));
        ASSERT_EQ(entries[i], v);
    }

    /* Truncated manager sequence GUID keeps position */
    const uint32_t mgr_trunc[] = {3u};
    c = make_read_chunk(g_arena, mgr_trunc, 1);
    rg = (nmo_guid_t){0xAAAAAAAAu, 0xBBBBBBBBu}; cnt = 123u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_chunk_start_manager_read_sequence(c, &rg, &cnt));
    ASSERT_EQ(0u, nmo_chunk_get_position(c));
    ASSERT_EQ(0u, rg.d1); ASSERT_EQ(0u, rg.d2); ASSERT_EQ(0u, cnt);

    /* Sub-chunk roundtrip */
    nmo_chunk_t *sub = make_write_chunk(g_arena, NULL, 0);
    ASSERT_NOT_NULL(sub);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(sub, 0x12345678u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_string(sub, "SubChunkData"));

    c = make_write_chunk(g_arena, NULL, 0);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_sub_chunk_sequence(c, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(c, sub));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(c, sub));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    uint32_t sub_cnt = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(c, &sub_cnt));
    ASSERT_EQ(2u, sub_cnt);
    for (int k = 0; k < 2; ++k) {
        nmo_chunk_t *rsub = NULL; uint32_t dw = 0;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_sub_chunk(c, &rsub));
        ASSERT_EQ(NMO_OK, nmo_chunk_start_read(rsub));
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(rsub, &dw));
        ASSERT_EQ(0x12345678u, dw);
        if (k == 0) {
            char *str = NULL;
            ASSERT_GT(nmo_chunk_read_string(rsub, &str), 0u);
            ASSERT_STR_EQ("SubChunkData", str);
        }
    }

    /* Sub-chunk manager_count independent of parent version */
    nmo_chunk_t *msub = make_write_chunk(g_arena, NULL, 0);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_manager_int(msub, mgr_guid, 42u));
    nmo_chunk_t *parent = make_write_chunk(g_arena, NULL, 0);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_sub_chunk_sequence(parent, 1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(parent, msub));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(parent));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(parent, &sub_cnt));
    ASSERT_EQ(1u, sub_cnt);
    parent->chunk_version = 4u;
    nmo_chunk_t *rmsub = NULL;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_sub_chunk(parent, &rmsub));
    ASSERT_NOT_NULL(rmsub);
    ASSERT_EQ(1u, rmsub->managers.count);

    /* Table-driven sub-chunk read rejections */
    const uint32_t trunc_sub[] = {5u};
    const uint32_t bad_mgr_sub[] = {7u, 0x10u, 0u, 0u, 0u, 0u, 0u, 1u};
    const struct { const uint32_t *w; size_t n; nmo_status_t err; } sub_errs[] = {
        { trunc_sub, ARR_LEN(trunc_sub), NMO_ERR_TRUNCATED_CHUNK },
        { bad_mgr_sub, ARR_LEN(bad_mgr_sub), NMO_ERR_INVALID_FORMAT },
    };
    for (size_t i = 0; i < ARR_LEN(sub_errs); ++i) {
        c = make_read_chunk(g_arena, sub_errs[i].w, sub_errs[i].n);
        nmo_chunk_t *out = (nmo_chunk_t *)1;
        ASSERT_EQ(sub_errs[i].err, nmo_chunk_read_sub_chunk(c, &out));
        ASSERT_NULL(out);
        ASSERT_EQ(0u, nmo_chunk_get_position(c));
    }

    /* Sub-chunk sequence header truncation */
    const uint32_t trunc_seq[] = {2u, 0u};
    c = make_read_chunk(g_arena, trunc_seq, ARR_LEN(trunc_seq));
    cnt = 123u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_chunk_start_read_sub_chunk_sequence(c, &cnt));
    ASSERT_EQ(0u, cnt);
    ASSERT_EQ(0u, nmo_chunk_get_position(c));

    /* Sub-chunk write rejects unencodable payload atomically */
    const uint32_t marker[] = {0x12345678u};
    parent = make_write_chunk(g_arena, marker, 1);
    const uint32_t opts_before = parent->chunk_options;
    const size_t saved_cap = sub->data.capacity;
    sub->data.capacity = 0u;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_chunk_write_sub_chunk(parent, sub));
    sub->data.capacity = saved_cap;
#if SIZE_MAX > UINT32_MAX
    const size_t saved_cnt = sub->data.count;
    sub->data.count = (size_t)UINT32_MAX + 1u;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_sub_chunk(parent, sub));
    sub->data.count = saved_cnt;
#endif
    ASSERT_EQ(1u, nmo_chunk_get_position(parent));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(parent));
    ASSERT_EQ(0u, parent->chunks.count);
    ASSERT_EQ(0u, parent->chunk_refs.count);
    ASSERT_EQ(opts_before, parent->chunk_options);
}

/* ============================================================================
 * Arrays & Validation
 * ============================================================================ */

TEST(chunk_api, arrays_roundtrip_and_rejections) {
    /* Roundtrip int & float arrays */
    nmo_chunk_t *c = make_write_chunk(g_arena, NULL, 0);
    int ints[] = {1, 2, 3, 4, 5};
    float floats[] = {1.5f, 2.5f, 3.5f};
    ASSERT_EQ(NMO_OK, nmo_chunk_write_array(c, ints, 5, sizeof(int)));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_array(c, floats, 3, sizeof(float)));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));

    void *raw = NULL; size_t cnt = 0, es = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_array(c, &raw, &cnt, &es));
    ASSERT_EQ(5u, cnt); ASSERT_EQ(sizeof(int), es);
    for (size_t i = 0; i < 5; ++i) ASSERT_EQ((int)(i + 1), ((int *)raw)[i]);

    ASSERT_EQ(NMO_OK, nmo_chunk_read_array(c, &raw, &cnt, &es));
    ASSERT_EQ(3u, cnt); ASSERT_EQ(sizeof(float), es);
    for (size_t i = 0; i < 3; ++i) ASSERT_FLOAT_EQ(floats[i], ((float *)raw)[i], 0.001f);

    /* Table-driven malformed / truncated array headers */
    const uint32_t h0[] = {0u, 2u};
    const uint32_t h1[] = {8u, 0u};
    const uint32_t h2[] = {8u, 2u, 0xAABBCCDDu};
    const uint32_t h3[] = {8u};
    const struct { const uint32_t *w; size_t n; nmo_status_t err; } bad_arrs[] = {
        { h0, ARR_LEN(h0), NMO_ERR_INVALID_FORMAT },
        { h1, ARR_LEN(h1), NMO_ERR_INVALID_FORMAT },
        { h2, ARR_LEN(h2), NMO_ERR_TRUNCATED_CHUNK },
        { h3, ARR_LEN(h3), NMO_ERR_TRUNCATED_CHUNK },
    };
    for (size_t i = 0; i < ARR_LEN(bad_arrs); ++i) {
        c = make_read_chunk(g_arena, bad_arrs[i].w, bad_arrs[i].n);
        raw = (void *)1; cnt = 123u; es = 456u;
        ASSERT_EQ(bad_arrs[i].err, nmo_chunk_read_array(c, &raw, &cnt, &es));
        ASSERT_EQ(0u, nmo_chunk_get_position(c));
        ASSERT_NULL(raw); ASSERT_EQ(0u, cnt); ASSERT_EQ(0u, es);
    }

    /* Typed & generic array unencodable counts / invalid sizes */
    const uint32_t marker[] = {0x12345678u};
    c = make_write_chunk(g_arena, marker, 1);
    const size_t huge = (size_t)INT32_MAX + 1u;
    const int32_t iv = 1; const float fv = 1.0f; const uint32_t dv = 1; const uint8_t bv = 1;
    const char *sv = "x";
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_int_array(c, &iv, huge));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_float_array(c, &fv, huge));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_dword_array(c, &dv, huge));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_byte_array(c, &bv, huge));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_string_array(c, &sv, huge));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_array(c, &bv, (size_t)INT_MAX + 1u, 1));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_array(c, &bv, 1, (size_t)INT_MAX + 1u));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_write_array(c, &bv, (size_t)INT_MAX, 2));
    ASSERT_EQ(1u, nmo_chunk_get_position(c));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(c));

    /* String array truncation is atomic */
    const uint32_t trunc_sa[] = {1u, 8u, 0xAABBCCDDu};
    c = make_read_chunk(g_arena, trunc_sa, ARR_LEN(trunc_sa));
    char **strs = (char **)1; cnt = 123u;
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK, nmo_chunk_read_string_array(c, &strs, &cnt, g_arena));
    ASSERT_EQ(0u, nmo_chunk_get_position(c));
    ASSERT_NULL(strs); ASSERT_EQ(0u, cnt);
}

/* ============================================================================
 * Allocation Failure Atomicity (OOM)
 * ============================================================================ */

TEST(chunk_api, direct_write_and_tracking_oom_are_atomic) {
    /* 1. Direct write & reserve OOM */
    oom_ctx_t ctx;
    oom_ctx_init(&ctx);
    uint32_t *wptr = NULL;
    ASSERT_EQ(NMO_OK, nmo_chunk_lock_write_buffer(ctx.chunk, 500u, &wptr));
    ASSERT_NOT_NULL(wptr);
    const size_t pos_b = nmo_chunk_get_position(ctx.chunk);
    const size_t sz_b = nmo_chunk_get_data_size(ctx.chunk);
    oom_ctx_arm(&ctx, true);

    wptr = (uint32_t *)(uintptr_t)1u;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_lock_write_buffer(ctx.chunk, 1u, &wptr));
    ASSERT_NULL(wptr);
    ASSERT_EQ(pos_b, nmo_chunk_get_position(ctx.chunk));
    ASSERT_EQ(sz_b, nmo_chunk_get_data_size(ctx.chunk));

    nmo_chunk_patch_token_t tok = {(const nmo_chunk_t *)(uintptr_t)1u, 1u, 1u};
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_reserve_u32(ctx.chunk, &tok));
    ASSERT_FALSE(nmo_chunk_patch_token_is_valid(tok));
    ASSERT_EQ(pos_b, nmo_chunk_get_position(ctx.chunk));
    ASSERT_EQ(sz_b, nmo_chunk_get_data_size(ctx.chunk));
    oom_ctx_dispose(&ctx);

    /* 2. Object ID & sequence tracking OOM */
    oom_ctx_init(&ctx);
    ASSERT_EQ(NMO_OK, nmo_chunk_array_reserve(&ctx.chunk->data, ctx.chunk->arena, sizeof(uint32_t), 64u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(ctx.chunk, 0x12345678u));
    while (ctx.chunk->ids.count < ctx.chunk->ids.capacity) {
        ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(ctx.chunk, 7u));
    }
    const size_t id_pos = nmo_chunk_get_position(ctx.chunk);
    const size_t id_sz = nmo_chunk_get_data_size(ctx.chunk);
    const size_t id_cnt = ctx.chunk->ids.count;
    const uint32_t id_opt = ctx.chunk->chunk_options;
    oom_ctx_arm(&ctx, true);

    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_write_object_id(ctx.chunk, 42u));
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_write_object_sequence_start(ctx.chunk, 1u));
    ASSERT_EQ(id_pos, nmo_chunk_get_position(ctx.chunk));
    ASSERT_EQ(id_sz, nmo_chunk_get_data_size(ctx.chunk));
    ASSERT_EQ(id_cnt, ctx.chunk->ids.count);
    ASSERT_EQ(id_opt, ctx.chunk->chunk_options);
    oom_ctx_dispose(&ctx);

    /* 3. Sub-chunk & sub-chunk-sequence OOM */
    oom_ctx_init(&ctx);
    nmo_chunk_t *sub = make_write_chunk(ctx.arena, (const uint32_t[]){0xAABBCCDDu}, 1);
    ASSERT_NOT_NULL(sub);
    nmo_chunk_close(sub);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(ctx.chunk, 0x12345678u));
    const uint32_t p_opt = ctx.chunk->chunk_options, s_opt = sub->chunk_options;
    const nmo_chunk_file_context_t *s_fc = sub->file_context;
#if SIZE_MAX > UINT32_MAX
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_start_sub_chunk_sequence(ctx.chunk, SIZE_MAX));
#endif
    oom_ctx_arm(&ctx, true);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_write_sub_chunk(ctx.chunk, sub));
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_start_sub_chunk_sequence(ctx.chunk, 1));
    ASSERT_EQ(1u, nmo_chunk_get_position(ctx.chunk));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(ctx.chunk));
    ASSERT_EQ(0u, ctx.chunk->chunks.count);
    ASSERT_EQ(0u, ctx.chunk->chunk_refs.count);
    ASSERT_EQ(p_opt, ctx.chunk->chunk_options);
    ASSERT_EQ(s_opt, sub->chunk_options);
    ASSERT_TRUE(s_fc == sub->file_context);
    oom_ctx_dispose(&ctx);

    /* 4. Manager sequence OOM */
    oom_ctx_init(&ctx);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(ctx.chunk, 0x12345678u));
    const nmo_guid_t mg = {0x11111111u, 0x22222222u};
#if SIZE_MAX > UINT32_MAX
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_start_manager_sequence(ctx.chunk, mg, SIZE_MAX));
#endif
    ASSERT_EQ(NMO_OK, nmo_chunk_start_manager_sequence(ctx.chunk, mg, 1));
    while (ctx.chunk->managers.count < ctx.chunk->managers.capacity) {
        ASSERT_EQ(NMO_OK, nmo_chunk_start_manager_sequence(ctx.chunk, mg, 1));
    }
    const size_t mpos = nmo_chunk_get_position(ctx.chunk);
    const size_t msz = nmo_chunk_get_data_size(ctx.chunk);
    const size_t mcnt = ctx.chunk->managers.count;
    const uint32_t mopt = ctx.chunk->chunk_options;
    oom_ctx_arm(&ctx, true);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_start_manager_sequence(ctx.chunk, mg, 1));
    ASSERT_EQ(mpos, nmo_chunk_get_position(ctx.chunk));
    ASSERT_EQ(msz, nmo_chunk_get_data_size(ctx.chunk));
    ASSERT_EQ(mcnt, ctx.chunk->managers.count);
    ASSERT_EQ(mopt, ctx.chunk->chunk_options);
    oom_ctx_dispose(&ctx);
}

TEST(chunk_api, array_write_and_read_oom_are_atomic) {
    /* Generic + typed array write OOM */
    oom_ctx_t ctx;
    oom_ctx_init(&ctx);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(ctx.chunk, 0x12345678u));

    enum { N = 3000 };
    static int32_t ints[N];
    static float floats[N];
    static uint32_t dwords[N];
    static uint8_t bytes[N];
    static const char *strings[N];
    memset(bytes, 0xA5, sizeof(bytes));
    for (size_t i = 0; i < N; ++i) strings[i] = "x";

    oom_ctx_arm(&ctx, false);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_write_array(ctx.chunk, bytes, sizeof(bytes), 1));
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_write_int_array(ctx.chunk, ints, N));
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_write_float_array(ctx.chunk, floats, N));
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_write_dword_array(ctx.chunk, dwords, N));
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_write_byte_array(ctx.chunk, bytes, N));
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_write_string_array(ctx.chunk, strings, N));
    ASSERT_EQ(1u, nmo_chunk_get_position(ctx.chunk));
    ASSERT_EQ(4u, nmo_chunk_get_data_size(ctx.chunk));
    oom_ctx_dispose(&ctx);

    /* Typed array read OOM */
    oom_ctx_init(&ctx);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(ctx.chunk, 600));
    for (int32_t i = 0; i < 600; ++i) ASSERT_EQ(NMO_OK, nmo_chunk_write_int(ctx.chunk, i));
    nmo_chunk_close(ctx.chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(ctx.chunk));

    oom_ctx_arm(&ctx, false);
    int32_t *arr = (int32_t *)1;
    size_t count = 123u;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_chunk_read_int_array(ctx.chunk, &arr, &count, ctx.arena));
    ASSERT_EQ(0u, nmo_chunk_get_position(ctx.chunk));
    ASSERT_NULL(arr);
    ASSERT_EQ(0u, count);
    oom_ctx_dispose(&ctx);
}

/* ============================================================================
 * Compression & CRC
 * ============================================================================ */

TEST(chunk_api, compression_and_crc) {
    /* Repetitive payload compresses & decompresses losslessly */
    nmo_chunk_t *c = make_write_chunk(g_arena, NULL, 0);
    for (int i = 0; i < 100; ++i) ASSERT_EQ(NMO_OK, nmo_chunk_write_int(c, 0x12345678));
    const size_t orig_bytes = nmo_chunk_get_data_size(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_compress(c, 6));
    ASSERT_LT(nmo_chunk_get_data_size(c), orig_bytes);
    ASSERT_EQ(NMO_OK, nmo_chunk_decompress(c));
    ASSERT_EQ(orig_bytes, nmo_chunk_get_data_size(c));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
    for (int i = 0; i < 100; ++i) {
        int32_t v = 0;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_int(c, &v));
        ASSERT_EQ(0x12345678, v);
    }

    /* compress_if_beneficial skips when threshold is unreachable */
    c = make_write_chunk(g_arena, NULL, 0);
    for (int i = 0; i < 64; ++i) ASSERT_EQ(NMO_OK, nmo_chunk_write_int(c, i));
    const size_t noisy = nmo_chunk_get_data_size(c);
    ASSERT_EQ(NMO_OK, nmo_chunk_compress_if_beneficial(c, 6, 0.01f));
    ASSERT_EQ(noisy, nmo_chunk_get_data_size(c));

    /* Invalid compression levels rejected atomically */
    const int bad_levels[] = {-2, 10};
    for (size_t k = 0; k < ARR_LEN(bad_levels); ++k) {
        c = make_write_chunk(g_arena, NULL, 0);
        for (uint32_t i = 0; i < 64u; ++i) ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(c, 0x11110000u + i));
        const size_t cnt_b = c->data.count;
        const uint32_t opt_b = c->chunk_options;
        uint32_t words_b[64];
        memcpy(words_b, c->data.data, sizeof(words_b));

        ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_compress(c, bad_levels[k]));
        ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_chunk_compress_if_beneficial(c, bad_levels[k], 1.0f));
        ASSERT_EQ(cnt_b, c->data.count);
        ASSERT_EQ(opt_b, c->chunk_options);
        ASSERT_EQ(0, memcmp(words_b, c->data.data, sizeof(words_b)));
    }

    /* CRC determinism & sensitivity */
    c = make_write_chunk(g_arena, (const uint32_t[]){0x11111111u, 0x22222222u, 0x33333333u}, 3);
    uint32_t crc1 = 0, crc2 = 0, crc3 = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_compute_crc(c, 1, &crc1));
    ASSERT_EQ(NMO_OK, nmo_chunk_compute_crc(c, 1, &crc2));
    ASSERT_EQ(crc1, crc2);
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(c, 0x44444444));
    ASSERT_EQ(NMO_OK, nmo_chunk_compute_crc(c, 1, &crc3));
    ASSERT_NE(crc3, crc1);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST_WITH_FIXTURE(chunk_api, primitives_string_buffer_and_guid_roundtrip, setup_arena, teardown_arena);
    REGISTER_TEST_WITH_FIXTURE(chunk_api, string_and_buffer_error_paths_are_atomic, setup_arena, teardown_arena);
    REGISTER_TEST_WITH_FIXTURE(chunk_api, object_ids_and_sequences, setup_arena, teardown_arena);
    REGISTER_TEST_WITH_FIXTURE(chunk_api, navigation_bounds_and_auto_expand, setup_arena, teardown_arena);
    REGISTER_TEST_WITH_FIXTURE(chunk_api, reserve_patch_and_direct_buffer_access, setup_arena, teardown_arena);
    REGISTER_TEST_WITH_FIXTURE(chunk_api, special_16bit_formats_and_failures, setup_arena, teardown_arena);
    REGISTER_TEST_WITH_FIXTURE(chunk_api, identifiers_seek_validation_and_eof, setup_arena, teardown_arena);
    REGISTER_TEST_WITH_FIXTURE(chunk_api, manager_sequences_and_sub_chunks, setup_arena, teardown_arena);
    REGISTER_TEST_WITH_FIXTURE(chunk_api, arrays_roundtrip_and_rejections, setup_arena, teardown_arena);
    REGISTER_TEST(chunk_api, direct_write_and_tracking_oom_are_atomic);
    REGISTER_TEST(chunk_api, array_write_and_read_oom_are_atomic);
    REGISTER_TEST_WITH_FIXTURE(chunk_api, compression_and_crc, setup_arena, teardown_arena);
TEST_MAIN_END()
