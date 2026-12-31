#include "region/nmo_memory_region.h"
#include "../../src/core/allocator_util.h"
#include "test_framework.h"
#include "../../src/region/memory_region_internal.h"
#include "../../src/region/region_patch.h"
#include "../../src/region/checkpoint_words.h"
#include "../../src/platform/checkpoint_pages.h"
#ifdef __APPLE__
#include <sys/wait.h>
#include <unistd.h>
#endif

TEST(memory_region, restores_allocations_and_free_list) {
    nmo_memory_region_t *r = nmo_memory_region_create(512 * 1024);
    ASSERT_NOT_NULL(r);
    nmo_allocator_t *a = nmo_memory_region_get_allocator(r);
    size_t empty = nmo_memory_region_used(r);
    unsigned char *first = nmo_alloc(a, 63, 64);
    void *hole = nmo_alloc(a, 160, 16);
    void *last = nmo_alloc(a, 15, 0);
    ASSERT_NOT_NULL(first);
    ASSERT_NOT_NULL(hole);
    ASSERT_NOT_NULL(last);
    ASSERT_EQ((uintptr_t)first % 64, 0u);
    memset(first, 15, 63);
    nmo_free(a, hole);
    nmo_region_image_t *before_reuse = nmo_region_image_create(r);
    ASSERT_NOT_NULL(before_reuse);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_memory_region_prepare(NULL, before_reuse));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_memory_region_restore(r, NULL));
    unsigned char *reuse = nmo_alloc(a, 65, 16);
    ASSERT_EQ(reuse, hole);
    for (size_t i = 0; i < 65; ++i)
        ASSERT_EQ(reuse[i], 0);
    memset(reuse, 31, 65);
    unsigned char *large = nmo_realloc_copy(a, first, 63, 200000, 8192);
    ASSERT_NOT_NULL(large);
    ASSERT_EQ((uintptr_t)large % 8192, 0u);
    ASSERT_EQ(large[62], 15);
    ASSERT_EQ(large[63], 0);
    large[199999] = 72;
    nmo_region_image_t *big = nmo_region_image_create(r);
    ASSERT_NOT_NULL(big);
    ASSERT_NULL(nmo_realloc_copy(a, large, 200000, 512 * 1024, 16));
    ASSERT_NULL(nmo_alloc(a, SIZE_MAX, 16));
    ASSERT_NULL(nmo_alloc(a, 16, 3));
    ASSERT_EQ(large[199999], 72);
    for (unsigned pass = 0; pass < 3; ++pass) {
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(r, before_reuse));
        ASSERT_EQ(first[62], 15);
        ASSERT_EQ(nmo_alloc(a, 65, 16), reuse);
        ASSERT_EQ(reuse[64], 0);
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(r, big));
        ASSERT_EQ(large[199999], 72);
        ASSERT_EQ(reuse[64], 31);
    }
    nmo_free(a, large);
    nmo_free(a, last);
    nmo_free(a, reuse);
    ASSERT_EQ(nmo_memory_region_used(r), empty);
    nmo_memory_region_destroy(r);
    r = nmo_memory_region_create(512 * 1024);
    ASSERT_NOT_NULL(r);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_memory_region_restore(r, big));
    ASSERT_EQ(nmo_memory_region_used(r), empty);
    nmo_region_image_destroy(big);
    nmo_region_image_destroy(before_reuse);
    nmo_memory_region_destroy(r);
    ASSERT_NULL(nmo_memory_region_create(SIZE_MAX));
}

TEST(memory_region, patch_handles_empty_images_and_rejects_corrupt_payloads) {
    unsigned char base[9000], target[12500], rebuilt[sizeof(target)];
    for (size_t i = 0; i < sizeof(target); ++i)
        target[i] = (unsigned char)(i * 7u);
    memcpy(base, target, sizeof(base));
    const size_t sizes[] = {0, 2000, sizeof(base), sizeof(target)};
    nmo_checkpoint_buffer_t buffer = {0};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        size_t size = sizes[i];
        nmo_region_patch_t patch = {0};
        ASSERT_TRUE(nmo_region_patch_encode(&patch, base, sizeof(base), target, size, NULL, 0, 0));
        if (size <= sizeof(base))
            ASSERT_EQ(0u, patch.stored_size);
        memset(rebuilt, 0xa5, sizeof(rebuilt));
        memcpy(rebuilt, base, size < sizeof(base) ? size : sizeof(base));
        ASSERT_EQ(NMO_OK, nmo_region_patch_prepare(&patch, sizeof(base), size, &buffer));
        nmo_region_patch_apply(&patch, &buffer, rebuilt, size);
        ASSERT_EQ(0, memcmp(rebuilt, target, size));
        nmo_region_patch_free(&patch);
    }

    target[0] ^= 9;
    target[8500] ^= 7;
    nmo_region_patch_t patch = {0};
    ASSERT_TRUE(nmo_region_patch_encode(&patch, base, sizeof(base), target, sizeof(target),
                                        NULL, 0, 0));
    ASSERT_TRUE(patch.stored_size < patch.raw_size);
    memset(patch.data, 0xff, patch.stored_size);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_region_patch_prepare(&patch, sizeof(base), sizeof(target), &buffer));
    patch.tiles[0].index = UINT32_MAX;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_region_patch_prepare(&patch, sizeof(base), sizeof(target), &buffer));
    nmo_region_patch_free(&patch);
    free(buffer.data);
}

TEST(memory_region, sparse_tile_preserves_absolute_line_bits_after_a_clean_prefix) {
    enum { LINE = NMO_REGION_PATCH_LINE, TILE = 64 * LINE };
    unsigned char base[2 * TILE + 1] = {0}, target[2 * TILE + 1] = {0};
    /* Exercise each byte lane, including the last byte of a full tile.
     * Two identical differences must not cancel in the group reduction. */
    for (size_t i = 0; i < TILE; ++i) {
        unsigned char *changed = target + 1 + TILE;
        changed[i] = 0x80;
        size_t other = i + LINE < TILE ? i + LINE : i;
        changed[other] = 0x80;
        nmo_region_patch_t patch = {0};
        ASSERT_TRUE(nmo_region_patch_encode_with_scratch(
            &patch, base + 1, 2 * TILE, target + 1, 2 * TILE, NULL, 0, 0,
            NMO_PATCH_DIRECTORY, NULL, NULL));
        ASSERT_EQ(1u, patch.count);
        ASSERT_EQ(1u, patch.tiles[0].index);
        ASSERT_EQ((UINT64_C(1) << (i / LINE)) | (UINT64_C(1) << (other / LINE)),
                  patch.tiles[0].lines);
        nmo_region_patch_free(&patch);
        changed[i] = 0;
        changed[other] = 0;
    }
}

TEST(memory_region, sparse_payload_keeps_line_order_after_clean_groups) {
    enum { LINE = NMO_REGION_PATCH_LINE, TILE = 64 * LINE };
    unsigned char base[TILE + 1] = {0}, target[TILE + 1], restored[TILE];
    nmo_checkpoint_buffer_t scratch = {0};
    for (size_t first = 0; first < 64; ++first) {
        memset(target, 0, sizeof(target));
        uint64_t mask = 0;
        for (size_t line = first; line < 64; line += 7) {
            target[(line + 1) * LINE] = (unsigned char)(line + 1);
            mask |= UINT64_C(1) << line;
        }
        nmo_region_patch_t patch = {0};
        ASSERT_TRUE(nmo_region_patch_encode_with_scratch(
            &patch, base + 1, TILE, target + 1, TILE, NULL, 0, 0,
            NMO_PATCH_PREFER_RAW, &scratch, NULL));
        ASSERT_EQ(1u, patch.count);
        ASSERT_EQ(mask, patch.tiles[0].lines);
        memset(restored, 0, sizeof(restored));
        nmo_region_patch_apply(&patch, &scratch, restored, TILE);
        ASSERT_EQ(0, memcmp(restored, target + 1, TILE));
        nmo_region_patch_free(&patch);
    }
    free(scratch.data);
}

TEST(memory_region, sparse_pairs_preserve_odd_lines_and_clipped_tail) {
    enum { LINE = NMO_REGION_PATCH_LINE, TILE = 64 * LINE, SIZE = 2 * TILE + 3 * LINE + 17 };
    unsigned char base[SIZE] = {0}, target[SIZE] = {0}, restored[SIZE + LINE] = {0};
    nmo_checkpoint_buffer_t scratch = {0};
    nmo_region_patch_t patch = {0};
    /* An even tile followed by an odd one and a partial final line. */
    target[LINE] = 1;
    target[TILE - 1] = 2;
    target[TILE] = 3;
    target[TILE + 8 * LINE] = 4;
    target[2 * TILE - 1] = 5;
    target[2 * TILE + LINE] = 6;
    target[SIZE - 1] = 7;
    memset(restored + SIZE, 0xa5, LINE);
    ASSERT_TRUE(nmo_region_patch_encode(&patch, base, SIZE, target, SIZE, NULL, 0, 0));
    ASSERT_EQ(3u, patch.count);
    ASSERT_EQ(NMO_OK, nmo_region_patch_prepare(&patch, SIZE, SIZE, &scratch));
    nmo_region_patch_apply(&patch, &scratch, restored, SIZE);
    ASSERT_EQ(0, memcmp(target, restored, SIZE));
    for (size_t i = SIZE; i < sizeof(restored); ++i)
        ASSERT_EQ(0xa5, restored[i]);
    nmo_region_patch_free(&patch);
    free(scratch.data);
}

TEST(memory_region, small_raw_patch_survives_scratch_reuse_and_compression_fallback) {
    enum { LIMIT = 40 * 1024 };
    unsigned char base[LIMIT + 1] = {0}, target[sizeof(base)], rebuilt[sizeof(base)];
    nmo_checkpoint_buffer_t raw = {0}, compressed = {0};
    nmo_region_patch_t raw_patch = {0}, compressed_patch = {0};
    memset(target, 17, sizeof(target));
    ASSERT_TRUE(nmo_region_patch_encode_with_scratch(
        &raw_patch, base, sizeof(base), target, LIMIT, NULL, 0, 0, NMO_PATCH_PREFER_RAW,
        &raw, &compressed));
    ASSERT_EQ(NMO_REGION_PATCH_RAW, raw_patch.encoding);
    ASSERT_EQ(LIMIT, raw_patch.stored_size);
    ASSERT_NULL(compressed.data);

    memset(target, 29, sizeof(target));
    ASSERT_TRUE(nmo_region_patch_encode_with_scratch(
        &compressed_patch, base, sizeof(base), target, sizeof(target), NULL, 0, 0, NMO_PATCH_PREFER_RAW,
        &raw, &compressed));
    ASSERT_EQ(NMO_REGION_PATCH_LZ4, compressed_patch.encoding);
    ASSERT_EQ(NMO_OK, nmo_region_patch_prepare(&compressed_patch, sizeof(base), sizeof(target), &raw));
    nmo_region_patch_apply(&compressed_patch, &raw, rebuilt, sizeof(target));
    ASSERT_EQ(0, memcmp(rebuilt, target, sizeof(target)));
    ASSERT_EQ(NMO_OK, nmo_region_patch_prepare(&raw_patch, sizeof(base), LIMIT, &raw));
    nmo_region_patch_apply(&raw_patch, &raw, rebuilt, LIMIT);
    memset(target, 17, LIMIT);
    ASSERT_EQ(0, memcmp(rebuilt, target, sizeof(target)));
    nmo_region_patch_free(&compressed_patch);
    nmo_region_patch_free(&raw_patch);
    free(raw.data);
    free(compressed.data);
}

TEST(memory_region, physics_word_matches_survive_partial_tails_and_window_wrap) {
    enum { CAPACITY = 1024 * 1024 + 17 };
    unsigned char *base = calloc(1, CAPACITY), *target = malloc(CAPACITY), *copy = malloc(CAPACITY);
    ASSERT_NOT_NULL(base);
    ASSERT_NOT_NULL(target);
    ASSERT_NOT_NULL(copy);
    /* Repeated words with varying literal prefixes, runs longer than 255,
     * and a second copy of a prefix beyond the 16-bit offset window. */
    for (size_t i = 0; i < CAPACITY; ++i) {
        size_t k = i % 4096;
        target[i] = k < 257 ? (unsigned char)(1 + k % 251) : 23;
        if (k == 310 + (i / 4096) % 8) target[i] = (unsigned char)(i / 4096);
    }
    nmo_checkpoint_buffer_t raw = {0}, compressed = {0};
    for (size_t tail = 0; tail <= 16; ++tail) {
        size_t size = CAPACITY - tail;
        nmo_region_patch_t patch = {0};
        ASSERT_TRUE(nmo_region_patch_encode_with_scratch(
            &patch, base, size, target, size, NULL, 0, 0, NMO_PATCH_PREFER_RAW, &raw, &compressed));
        ASSERT_EQ(NMO_REGION_PATCH_LZ4, patch.encoding);
        memset(raw.data, 0, raw.capacity);
        memset(copy, 0, size);
        ASSERT_EQ(NMO_OK, nmo_region_patch_prepare(&patch, size, size, &raw));
        nmo_region_patch_apply(&patch, &raw, copy, size);
        ASSERT_EQ(0, memcmp(copy, target, size));
        nmo_region_patch_free(&patch);
    }
    free(compressed.data);
    free(raw.data);
    free(copy);
    free(target);
    free(base);
}

static void check_large_patch(nmo_patch_policy_t policy, size_t size, size_t limit) {
    /* Half of each tile is noise. Exercise both sides of the fast output
     * budget and require lossless decoding after the scratch is reused. */
    unsigned char *base = calloc(1, size), *target = malloc(size), *rebuilt = malloc(size);
    ASSERT_NOT_NULL(base);
    ASSERT_NOT_NULL(target);
    ASSERT_NOT_NULL(rebuilt);
    uint32_t seed = 1;
    for (size_t i = 0; i < size; ++i) {
        seed = seed * 1664525u + 1013904223u;
        target[i] = i % 4096 < 2048 ? (unsigned char)(seed >> 24) : 17;
    }
    nmo_checkpoint_buffer_t raw = {0}, compressed = {0};
    nmo_region_patch_t patch = {0};
    ASSERT_TRUE(nmo_region_patch_encode_with_scratch(
        &patch, base, size, target, size, NULL, 0, 0, policy, &raw, &compressed));
    ASSERT_EQ(NMO_REGION_PATCH_LZ4, patch.encoding);
    ASSERT_TRUE(patch.stored_size < size);
    if (size / 2 < limit)
        ASSERT_TRUE(patch.stored_size < limit);
    else
        ASSERT_TRUE(patch.stored_size > limit);
    memset(raw.data, 0, raw.capacity);
    ASSERT_EQ(NMO_OK, nmo_region_patch_prepare(&patch, size, size, &raw));
    nmo_region_patch_apply(&patch, &raw, rebuilt, size);
    ASSERT_EQ(0, memcmp(rebuilt, target, size));
    nmo_region_patch_free(&patch);
    free(raw.data);
    free(compressed.data);
    free(base);
    free(target);
    free(rebuilt);
}

TEST(memory_region, large_physics_patch_retries_compression_without_losing_lines) {
    check_large_patch(NMO_PATCH_PREFER_RAW, 192 * 1024, 128 * 1024);
    check_large_patch(NMO_PATCH_PREFER_RAW, 256 * 1024, 128 * 1024);
    check_large_patch(NMO_PATCH_PREFER_RAW, 768 * 1024, 256 * 1024);
}

TEST(memory_region, large_engine_patch_retries_compression_without_losing_lines) {
    check_large_patch(NMO_PATCH_PREFER_WORDS, 256 * 1024, 256 * 1024);
    /* A partial line just beyond the word packing limit uses only LZ4. */
    check_large_patch(NMO_PATCH_PREFER_WORDS, 256 * 1024 + 17, 256 * 1024);
    check_large_patch(NMO_PATCH_PREFER_WORDS, 512 * 1024, 256 * 1024);
    check_large_patch(NMO_PATCH_PREFER_WORDS, 960 * 1024, 320 * 1024);
}

TEST(memory_region, large_engine_changes_keep_the_smaller_encoding) {
    /* One changed word per group, with recurring values. Both codecs can
     * pack the zeros, but only LZ4 can reuse the recurring words. */
    enum { SIZE = 240 * 1024 };
    unsigned char *root = calloc(1, SIZE), *live = calloc(1, SIZE), *restored = malloc(SIZE);
    ASSERT_NOT_NULL(root);
    ASSERT_NOT_NULL(live);
    ASSERT_NOT_NULL(restored);
    uint32_t seed = 1;
    for (size_t i = 0; i < SIZE; i += 16) {
        if (i % 48 == 0) seed = seed * 1664525u + 1013904223u;
        memcpy(live + i, &seed, sizeof(seed));
    }
    nmo_region_patch_t fast = {0}, compact = {0};
    ASSERT_TRUE(nmo_region_patch_encode_fast(&fast, root, SIZE, live, SIZE, NULL, 0, 0));
    ASSERT_TRUE(nmo_region_patch_encode(&compact, root, SIZE, live, SIZE, NULL, 0, 0));
    ASSERT_TRUE(fast.stored_size <= compact.stored_size || fast.stored_size <= 64 * 1024);
    nmo_checkpoint_buffer_t scratch = {0};
    ASSERT_EQ(NMO_OK, nmo_region_patch_prepare(&fast, SIZE, SIZE, &scratch));
    nmo_region_patch_apply(&fast, &scratch, restored, SIZE);
    ASSERT_EQ(0, memcmp(restored, live, SIZE));
    nmo_region_patch_free(&compact);
    nmo_region_patch_free(&fast);
    free(scratch.data);
    free(restored);
    free(live);
    free(root);
}

TEST(memory_region, word_candidate_is_bounded_by_packed_line_bytes) {
    /* One nonzero byte per line makes word coding fit the early-return
     * budget. A trailing partial line puts the packed block over 256 KiB. */
    enum { LIMIT = 256 * 1024, SIZE = LIMIT + 1 };
    unsigned char *base = calloc(1, SIZE), *target = calloc(1, SIZE), *restored = malloc(SIZE);
    ASSERT_NOT_NULL(base);
    ASSERT_NOT_NULL(target);
    ASSERT_NOT_NULL(restored);
    for (size_t i = 0; i < SIZE; i += NMO_REGION_PATCH_LINE)
        target[i] = 1;
    nmo_checkpoint_buffer_t unpacked = {0};
    for (size_t size = LIMIT; size <= SIZE; ++size) {
        nmo_region_patch_t patch = {0};
        ASSERT_TRUE(nmo_region_patch_encode_fast(&patch, base, SIZE, target, size, NULL, 0, 0));
        ASSERT_EQ(size, patch.raw_size);
        if (size == LIMIT && nmo_checkpoint_words_accelerated())
            ASSERT_EQ(NMO_REGION_PATCH_WORDS, patch.encoding);
        else
            ASSERT_EQ(NMO_REGION_PATCH_LZ4, patch.encoding);
        ASSERT_EQ(NMO_OK, nmo_region_patch_prepare(&patch, SIZE, size, &unpacked));
        memset(restored, 0, SIZE);
        nmo_region_patch_apply(&patch, &unpacked, restored, size);
        ASSERT_EQ(0, memcmp(restored, target, size));
        nmo_region_patch_free(&patch);
    }
    free(unpacked.data);
    free(restored);
    free(target);
    free(base);
}

TEST(memory_region, paged_changes_survive_sibling_reuse_and_anchor_release) {
    enum { TILE = 4096, SIZE = 64 * TILE + 17 };
    unsigned char *root = calloc(1, SIZE), *live = malloc(SIZE), *restored = malloc(SIZE);
    ASSERT_NOT_NULL(root);
    ASSERT_NOT_NULL(live);
    ASSERT_NOT_NULL(restored);
    uint32_t seed = 17;
    for (size_t i = 0; i < SIZE; ++i) {
        seed = seed * 1664525u + 1013904223u;
        live[i] = (unsigned char)(seed >> 24);
    }
    nmo_region_patch_t a = {0}, b = {0}, c = {0};
    nmo_checkpoint_buffer_t first = {0}, second = {0};
    ASSERT_TRUE(nmo_region_patch_encode_with_scratch(
        &a, root, SIZE, live, SIZE, NULL, 0, 0, NMO_PATCH_SHARE_PAGES, &first, NULL));
    ASSERT_EQ(NMO_REGION_PATCH_PAGES, a.encoding);
    /* Drop the first tile to shift packed offsets. Change one byte per
     * alternate tile and shorten the partial last line. */
    memset(live, 0, TILE);
    for (size_t i = TILE; i < SIZE - TILE; i += 2 * TILE)
        live[i] ^= 1;
    ASSERT_TRUE(nmo_region_patch_encode_reusing(
        &b, root, SIZE, live, SIZE - 8, NULL, 0, 0, NMO_PATCH_SHARE_PAGES, &second, NULL,
        &a, first.data));
    ASSERT_TRUE(b.pages[1] == a.pages[2]);
    ASSERT_TRUE(b.pages[0] != a.pages[1]);
    ASSERT_TRUE(nmo_region_patch_bytes(&b) < SIZE / 4);
    memset(second.data, 0, second.capacity);
    ASSERT_EQ(NMO_OK, nmo_region_patch_prepare_reusing(
        &b, SIZE, SIZE - 8, &second, &a, first.data));
    memset(restored, 0, SIZE);
    nmo_region_patch_apply(&b, &second, restored, SIZE - 8);
    ASSERT_EQ(0, memcmp(live, restored, SIZE - 8));
    nmo_region_patch_free(&a);
    for (size_t i = TILE; i < SIZE - TILE; i += 2 * TILE)
        live[i + 1] ^= 2;
    ASSERT_TRUE(nmo_region_patch_encode_reusing(
        &c, root, SIZE, live, SIZE, NULL, 0, 0, NMO_PATCH_SHARE_PAGES, &first, NULL,
        &b, second.data));
    nmo_region_patch_free(&b);
    memset(first.data, 0, first.capacity);
    ASSERT_EQ(NMO_OK, nmo_region_patch_prepare(&c, SIZE, SIZE, &first));
    memset(restored, 0, SIZE);
    nmo_region_patch_apply(&c, &first, restored, SIZE);
    ASSERT_EQ(0, memcmp(live, restored, SIZE));
    nmo_region_patch_free(&c);
    free(second.data);
    free(first.data);
    free(restored);
    free(live);
    free(root);
}

TEST(memory_region, word_encoding_checks_every_control_and_literal_tail) {
    enum { BLOCK = 256 * 16, CAPACITY = BLOCK + 15 };
    static const size_t length[] = {0, 1, 2, 4};
    unsigned char raw[CAPACITY] = {0}, decoded[CAPACITY + 1], wire[CAPACITY + 2];
    for (size_t g = 0; g < 256; ++g) {
        for (size_t j = 0; j < 4; ++j) {
            size_t n = length[(g >> (j * 2)) & 3];
            for (size_t k = 0; k < n; ++k)
                raw[g * 16 + j * 4 + k] = (unsigned char)(1 + (g + j + k) % 255);
        }
    }
    memset(raw + BLOCK, 173, 15);
    for (size_t tail = 0; tail <= 15; ++tail) {
        size_t stored = 0, size = BLOCK + tail;
        unsigned char *bytes = nmo_checkpoint_words_encode(raw, size, size, &stored);
        ASSERT_NOT_NULL(bytes);
        ASSERT_NULL(nmo_checkpoint_words_encode(raw, size, stored - 1, &stored));
        for (size_t g = 0; g < 256; ++g)
            ASSERT_EQ((unsigned char)g, bytes[g]);
        ASSERT_TRUE(nmo_checkpoint_words_decode(bytes, stored, decoded + 1, size));
        ASSERT_EQ(0, memcmp(decoded + 1, raw, size));
        memcpy(wire + 1, bytes, stored);
        free(bytes);
        wire[stored + 1] = 0;
        ASSERT_FALSE(nmo_checkpoint_words_decode(wire + 1, stored - 1, decoded + 1, size));
        ASSERT_FALSE(nmo_checkpoint_words_decode(wire + 1, stored + 1, decoded + 1, size));
        wire[1] = 255;
        ASSERT_FALSE(nmo_checkpoint_words_decode(wire + 1, stored, decoded + 1, size));
    }
    ASSERT_FALSE(nmo_checkpoint_words_decode(wire, 0, decoded, 16));
    ASSERT_FALSE(nmo_checkpoint_words_decode(wire, 0, decoded, 15));
}

TEST(memory_region, sparse_patch_switches_siblings_with_different_watermarks) {
    /* All lines of the final tile are present, but the last byte is past the watermark. */
    unsigned char root[8501], left[4507], right[16383], live[sizeof(right)];
    for (size_t i = 0; i < sizeof(root); ++i)
        root[i] = (unsigned char)(i * 19);
    memcpy(left, root, sizeof(left));
    memcpy(right, root, sizeof(root));
    memset(right + sizeof(root), 27, sizeof(right) - sizeof(root));
    left[5] ^= 1;
    left[4099] ^= 2;
    left[4500] ^= 16;
    right[4098] ^= 4;
    right[8192] ^= 8;
    nmo_region_patch_t a = {0}, b = {0};
    nmo_checkpoint_buffer_t buffer = {0};
    ASSERT_TRUE(nmo_region_patch_encode(&a, root, sizeof(root), left, sizeof(left), NULL, 0, 0));
    ASSERT_TRUE(nmo_region_patch_encode(&b, root, sizeof(root), right, sizeof(right), NULL, 0, 0));
    memset(live, 0xee, sizeof(live));
    memcpy(live, left, sizeof(left));
    ASSERT_EQ(NMO_OK, nmo_region_patch_prepare(&b, sizeof(root), sizeof(right), &buffer));
    nmo_region_patch_undo(&a, sizeof(left), &b, root, sizeof(root), live, sizeof(right));
    nmo_region_patch_apply(&b, &buffer, live, sizeof(right));
    ASSERT_EQ(0, memcmp(live, right, sizeof(right)));
    ASSERT_EQ(NMO_OK, nmo_region_patch_prepare(&a, sizeof(root), sizeof(left), &buffer));
    nmo_region_patch_undo(&b, sizeof(right), &a, root, sizeof(root), live, sizeof(left));
    nmo_region_patch_apply(&a, &buffer, live, sizeof(left));
    ASSERT_EQ(0, memcmp(live, left, sizeof(left)));

    nmo_region_tile_t *last = &a.tiles[a.count - 1];
    uint64_t valid = last->lines;
    last->lines |= UINT64_C(1) << 63;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_region_patch_prepare(&a, sizeof(root), sizeof(left), &buffer));
    last->lines = valid;
    last = &b.tiles[b.count - 1];
    valid = last->lines;
    ASSERT_TRUE(valid == UINT64_MAX);
    last->lines = valid & ~UINT64_C(1);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_region_patch_prepare(&b, sizeof(root), sizeof(right), &buffer));
    last->lines = valid;
    ASSERT_TRUE(b.stored_size < b.raw_size);
    b.stored_size = 1;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_region_patch_prepare(&b, sizeof(root), sizeof(right), &buffer));
    free(buffer.data);
    nmo_region_patch_free(&a);
    nmo_region_patch_free(&b);
}

#ifdef NMO_COW_ENABLED
static bool find_derived_change(void *ctx, const unsigned char *live,
                                const unsigned char *before, size_t n)
{
    unsigned *found = ctx;
    for (size_t i = 0; i < n; ++i) {
        if (live[i] == 7 && before[i] == 24) *found |= 1;
        if (live[i] == 15 && before[i] == 7) *found |= 2;
    }
    return true;
}

TEST(memory_region, derived_layout_includes_clean_parent_pages_and_new_tails) {
    const size_t size = 2 * 1024 * 1024 + 17;
    for (int track = 0; track < 2; ++track) {
        nmo_memory_region_t *r = nmo_memory_region_create(size * 2);
        ASSERT_NOT_NULL(r);
        nmo_allocator_t *alloc = nmo_memory_region_get_allocator(r);
        unsigned char *data = nmo_alloc(alloc, size, 16);
        ASSERT_NOT_NULL(data);
        memset(data, 7, size);
        nmo_region_image_t *root = nmo_region_image_create(r);
        ASSERT_NOT_NULL(root);
        if (track) nmo_region_image_track_root(root);
        data[65536] = 24;
        nmo_region_image_t *same = nmo_region_derive(r, root);
        ASSERT_NOT_NULL(same);
        ASSERT_NULL(nmo_region_derive(r, same));
        unsigned char *extra = nmo_alloc(alloc, 65539, 16);
        ASSERT_NOT_NULL(extra);
        extra[65538] = 77;
        nmo_region_image_t *grown = nmo_region_derive(r, root);
        ASSERT_NOT_NULL(grown);
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(r, root));
        data[131072] = 15;
        nmo_region_image_t *directory = nmo_region_project_changes(r, same);
        ASSERT_NOT_NULL(directory);
        unsigned found = 0;
        ASSERT_TRUE(nmo_region_visit_saved_changes(directory, find_derived_change, &found));
        ASSERT_EQ(3u, found);
        nmo_region_image_destroy(directory);
        for (int i = 0; i < 2; ++i) {
            ASSERT_EQ(NMO_OK, nmo_memory_region_restore(r, root));
            ASSERT_EQ(NMO_OK, nmo_memory_region_prepare(r, grown));
            nmo_memory_region_commit(r, grown, root);
            ASSERT_EQ(77, extra[65538]);
            ASSERT_EQ(24, data[65536]);
            ASSERT_TRUE(nmo_region_image_matches(r, grown));
            extra[65538] = 0;
            ASSERT_EQ(NMO_OK, nmo_memory_region_restore(r, same));
            ASSERT_TRUE(nmo_region_image_matches(r, same));
        }
        nmo_region_image_destroy(grown);
        nmo_region_image_destroy(same);
        nmo_region_image_destroy(root);
        nmo_memory_region_destroy(r);
    }
}
#endif

TEST(memory_region, arbitrary_writes_rollback_after_saved_and_unsaved_transitions) {
    const size_t size = 2 * 1024 * 1024;
    nmo_memory_region_t *region = nmo_memory_region_create(size * 2);
    ASSERT_NOT_NULL(region);
    unsigned char *data = nmo_alloc(nmo_memory_region_get_allocator(region), size, 16);
    ASSERT_NOT_NULL(data);
    memset(data, 37, size);
    nmo_region_image_t *root = nmo_region_image_create(region);
    ASSERT_NOT_NULL(root);
    data[9] = 3;
#ifdef NMO_COW_ENABLED
    nmo_region_image_t *directory = nmo_region_project_changes(region, root);
    ASSERT_NOT_NULL(directory);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_memory_region_prepare(region, directory));
    ASSERT_FALSE(nmo_region_image_matches(region, directory));
    ASSERT_EQ(3, data[9]);
    nmo_region_image_destroy(directory);
#endif
    nmo_region_image_t *left = nmo_memory_region_capture_relative(region, root);
    ASSERT_NOT_NULL(left);
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, root));
    data[65536] = 4;
    nmo_region_image_t *right = nmo_memory_region_capture_relative(region, root);
    ASSERT_NOT_NULL(right);
    for (unsigned pass = 0; pass < 3; ++pass) {
        ASSERT_EQ(NMO_OK, nmo_memory_region_prepare(region, left));
        nmo_memory_region_commit(region, left, right);
        ASSERT_TRUE(nmo_region_image_matches(region, left));
        /* Previously untouched pages, including the root's partial final page. */
        data[(pass + 1) * 262144] = 0;
        data[size - 1] = 0;
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, right));
        ASSERT_TRUE(nmo_region_image_matches(region, right));
    }
#ifdef __APPLE__
    int pipe_fd[2];
    ASSERT_EQ(0, pipe(pipe_fd));
    ASSERT_EQ(1, write(pipe_fd[1], "x", 1));
    ASSERT_EQ(1, read(pipe_fd[0], data + 1340000, 1));
    close(pipe_fd[1]);
    close(pipe_fd[0]);
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, right));
    ASSERT_TRUE(nmo_region_image_matches(region, right));
    pid_t child = fork();
    ASSERT_TRUE(child >= 0);
    if (!child) {
        data[1500000] = 0;
        _exit(nmo_memory_region_restore(region, left) == NMO_OK &&
                      nmo_region_image_matches(region, left)
                  ? 0
                  : 1);
    }
    int status;
    ASSERT_EQ(child, waitpid(child, &status, 0));
    ASSERT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    ASSERT_TRUE(nmo_region_image_matches(region, right));
    data[1510000] = 0;
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, right));
    ASSERT_TRUE(nmo_region_image_matches(region, right));
#endif
    nmo_region_image_destroy(right);
    nmo_region_image_destroy(left);
    nmo_region_image_destroy(root);
    nmo_memory_region_destroy(region);
}

TEST(memory_region, sparse_capture_keeps_writes_across_bands_and_repeated_rollbacks) {
    const size_t mib = 1024 * 1024, size = 19 * mib + 131;
    nmo_memory_region_t *region = nmo_memory_region_create(size + mib);
    ASSERT_NOT_NULL(region);
    unsigned char *live = nmo_alloc(nmo_memory_region_get_allocator(region), size, 64);
    unsigned char *expected = malloc(size);
    ASSERT_NOT_NULL(live);
    ASSERT_NOT_NULL(expected);
    memset(live, 17, size);
    nmo_region_image_t *root = nmo_region_image_create(region);
    ASSERT_NOT_NULL(root);
    nmo_region_image_track_root(root);
#ifdef __APPLE__
    ASSERT_TRUE(nmo_memory_region_buffer_bytes(region) > 0);
#endif
    ASSERT_TRUE(nmo_region_image_matches(region, root));

    live[mib] = 31;
    live[18 * mib] = 32;
    live[size - 1] = 33;
    nmo_region_image_t *first = nmo_memory_region_capture_relative(region, root);
    ASSERT_NOT_NULL(first);
    live[mib] = 17;
    live[mib + 19] = 41;
    live[17 * mib] = 42;
    /* A later capture adds distant cold ranges alongside existing hot pages. */
    live[3 * mib] = 43;
    memset(live + 10 * mib, 44, 16 * nmo_platform_page_size());
    memcpy(expected, live, size);
    nmo_region_image_t *second = nmo_memory_region_capture_relative(region, root);
    ASSERT_NOT_NULL(second);
    ASSERT_EQ(0, memcmp(live, expected, size));

    for (unsigned i = 0; i < 3; ++i) {
        /* New pages in both bands, an already promoted page, and the tail. */
        live[(2 + i) * mib] = 51;
        live[(16 * mib) + i * 65536] = 52;
        live[mib + 19] = 53;
        live[size - 1] = 54;
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, second));
        ASSERT_EQ(0, memcmp(live, expected, size));
    }
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, first));
    ASSERT_EQ(live[mib], 31);
    ASSERT_EQ(live[17 * mib], 17);
    /* Discover a new page during rollback, then write it again without
     * changing the private page count before the next capture. */
    live[7 * mib] = 91;
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, first));
    ASSERT_EQ(17, live[7 * mib]);
    live[7 * mib] = 92;
    nmo_region_image_t *third = nmo_memory_region_capture_relative(region, root);
    ASSERT_NOT_NULL(third);
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, second));
    ASSERT_EQ(0, memcmp(live, expected, size));
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, third));
    ASSERT_EQ(92, live[7 * mib]);
    ASSERT_TRUE(nmo_region_image_matches(region, third));
    nmo_region_image_destroy(third);
    nmo_region_image_destroy(second);
    nmo_region_image_destroy(first);
    nmo_region_image_destroy(root);
    nmo_memory_region_destroy(region);
    free(expected);
}

TEST(memory_region, busy_roots_discover_late_writes_after_other_roots_retire) {
    enum { WORLDS = 4 };
    const size_t page = nmo_platform_page_size();
    const size_t size = 273 * page + 19;
    nmo_memory_region_t *regions[WORLDS];
    nmo_region_image_t *roots[WORLDS];
    unsigned char *data[WORLDS];
    for (size_t i = 0; i < WORLDS; ++i) {
        regions[i] = nmo_memory_region_create(size + 4 * page);
        ASSERT_NOT_NULL(regions[i]);
        data[i] = nmo_alloc(nmo_memory_region_get_allocator(regions[i]), size, page);
        ASSERT_NOT_NULL(data[i]);
        memset(data[i], (int)i, size);
        roots[i] = nmo_region_image_create(regions[i]);
        ASSERT_NOT_NULL(roots[i]);
        nmo_region_image_track_root(roots[i]);
    }

    /* The last root starts under contention. Its existing bands must
     * keep working when retiring siblings enables helper lanes again. */
    size_t last = WORLDS - 1;
    unsigned char *live = data[last];
    nmo_memory_region_t *r = regions[last];
    nmo_region_image_t *root = roots[last];
    live[page] = 44;
    live[263 * page] = 55;
    nmo_region_image_t *child = nmo_memory_region_capture_relative(r, root);
    ASSERT_NOT_NULL(child);
    for (size_t i = 0; i < last; ++i) {
        data[i][(i + 1) * page] = 77;
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(regions[i], roots[i]));
        ASSERT_TRUE(nmo_region_image_matches(regions[i], roots[i]));
        nmo_region_image_destroy(roots[i]);
        nmo_memory_region_destroy(regions[i]);
    }
    live[127 * page] = 88;
    live[258 * page] = 99;
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(r, root));
    ASSERT_TRUE(nmo_region_image_matches(r, root));
    live[255 * page] = 22;
    live[size - 1] = 33;
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(r, child));
    ASSERT_TRUE(nmo_region_image_matches(r, child));
    ASSERT_EQ(44, live[page]);
    ASSERT_EQ(55, live[263 * page]);
    ASSERT_EQ(last, live[255 * page]);
    ASSERT_EQ(last, live[size - 1]);
    nmo_region_image_destroy(child);
    nmo_region_image_destroy(root);
    nmo_memory_region_destroy(r);
}

TEST(memory_region, root_probes_learn_late_writes_before_first_child) {
    const size_t page = nmo_platform_page_size();
    /* Exercise both the untracked small image and several partial index bands. */
    const size_t sizes[] = {7 * page + 37, 769 * page + 37};
    for (size_t k = 0; k < 2; ++k) {
        size_t size = sizes[k];
        nmo_memory_region_t *region = nmo_memory_region_create(size + 4 * page);
        ASSERT_NOT_NULL(region);
        unsigned char *live = nmo_alloc(nmo_memory_region_get_allocator(region), size, page);
        ASSERT_NOT_NULL(live);
        memset(live, 7, size);
        nmo_region_image_t *root = nmo_region_image_create(region);
        ASSERT_NOT_NULL(root);
        nmo_region_image_track_root(root);
        for (size_t i = 0; i < 16; ++i) {
            volatile unsigned char *same = live + page;
            *same = *same;
            live[0] = 1;
            live[size - 1] = 2;
            if (i >= 4)
                live[page] = 3;
            if (i >= 8)
                live[(k ? 511 : 3) * page + 19] = 4;
            ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, root));
            ASSERT_TRUE(nmo_region_image_matches(region, root));
        }

        /* A first capture can add a private page after the last root probe. */
        live[size - 2 * page] = 5;
        live[0] = 6;
        nmo_region_image_t *child = nmo_memory_region_capture_relative(region, root);
        ASSERT_NOT_NULL(child);
        ASSERT_TRUE(nmo_region_image_matches(region, child));
        live[2 * page] = 8;
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, root));
        ASSERT_TRUE(nmo_region_image_matches(region, root));
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, child));
        ASSERT_EQ(5, live[size - 2 * page]);
        ASSERT_EQ(6, live[0]);
        ASSERT_EQ(7, live[2 * page]);
        nmo_region_image_destroy(child);
        nmo_region_image_destroy(root);
        nmo_memory_region_destroy(region);
    }
}

TEST(memory_region, growing_dirty_ranges_keep_unchanged_siblings) {
    const size_t page = nmo_platform_page_size();
    const size_t size = 371 * page + 19;
    nmo_memory_region_t *region = nmo_memory_region_create(size + 4 * page);
    ASSERT_NOT_NULL(region);
    unsigned char *live = nmo_alloc(nmo_memory_region_get_allocator(region), size, page);
    ASSERT_NOT_NULL(live);
    memset(live, 7, size);
    nmo_region_image_t *root = nmo_region_image_create(region);
    ASSERT_NOT_NULL(root);
    nmo_region_image_track_root(root);

    /* Insert pages before and between old entries in both a full band and
     * a short final band. Old pages are still writable after every restore. */
    const size_t offsets[] = {191, 309, 63, 280, 0, 190, 257, 189, 310, 62, 64, 370};
    const size_t count = sizeof(offsets) / sizeof(offsets[0]);
    for (size_t i = 0; i < count; ++i) {
        for (size_t j = 0; j <= i; ++j)
            live[offsets[j] * page + 13] = (unsigned char)(80 + j);
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, root));
        ASSERT_TRUE(nmo_region_image_matches(region, root));
    }
    for (size_t i = 0; i < count; ++i)
        live[offsets[i] * page + 13] = (unsigned char)(80 + i);
    live[33 * page] = 42;
    nmo_region_image_t *child = nmo_memory_region_capture_relative(region, root);
    ASSERT_NOT_NULL(child);
    live[304 * page] = 99;
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, root));
    ASSERT_TRUE(nmo_region_image_matches(region, root));
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, child));
    ASSERT_EQ(42, live[33 * page]);
    ASSERT_EQ(7, live[304 * page]);
    for (size_t i = 0; i < count; ++i)
        ASSERT_EQ(80 + i, live[offsets[i] * page + 13]);
    nmo_region_image_destroy(child);
    nmo_region_image_destroy(root);
    nmo_memory_region_destroy(region);
}

TEST(memory_region, first_child_and_sparse_dirty_groups_restore_every_byte) {
    const size_t page = nmo_platform_page_size();
    const size_t pages = 1030;
    const size_t size = pages * page + 513;
    nmo_memory_region_t *region = nmo_memory_region_create(size + 2 * page);
    ASSERT_NOT_NULL(region);
    unsigned char *live = nmo_alloc(nmo_memory_region_get_allocator(region), size, page);
    unsigned char *expected = malloc(size);
    ASSERT_NOT_NULL(live);
    ASSERT_NOT_NULL(expected);
    for (size_t i = 0; i < size; ++i) expected[i] = (unsigned char)(i / page + i * 31u);
    memcpy(live, expected, size);
    nmo_region_image_t *root = nmo_region_image_create(region);
    ASSERT_NOT_NULL(root);
    nmo_region_image_track_root(root);

    /* The initial rollback covers a non-divisible page count and a partial
     * final page. A marker on every page checks all mapping boundaries. */
    for (size_t i = 0; i < size; i += page)
        live[i] ^= 0xff;
    live[size - 1] ^= 0xff;
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, root));
    ASSERT_EQ(0, memcmp(live, expected, size));

    const size_t edges[] = {16 * page - 3, 256 * page - 3, 512 * page - 3,
                            768 * page - 3, 1024 * page - 3, size - 7};
    for (size_t i = 0; i < sizeof(edges) / sizeof(edges[0]); ++i)
        memset(live + edges[i], 45, 7);
    nmo_region_image_t *first = nmo_memory_region_capture_relative(region, root);
    ASSERT_NOT_NULL(first);
    for (size_t i = 0; i < sizeof(edges) / sizeof(edges[0]); ++i)
        memset(expected + edges[i], 45, 7);
    ASSERT_EQ(0, memcmp(live, expected, size));
    /* The shadow counts stay zero when a frame writes only previously captured
     * pages. Restore must still finish copying the hot pages before applying the patch. */
    for (size_t i = 0; i < sizeof(edges) / sizeof(edges[0]); ++i)
        live[edges[i]] ^= 0xff;
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, first));
    ASSERT_EQ(0, memcmp(live, expected, size));
    for (size_t round = 0; round < 2; ++round) {
        /* Touch a mixture of known, new, same-value and distant pages. */
        volatile unsigned char *same = live + 32 * page;
        *same = *same;
        live[33 * page + 7] ^= 0xff;
        memset(live + 36 * page, 83, 4 * page);
        for (size_t j = 1 + round; j < pages; j += 47)
            memset(live + j * page, 17, page);
        for (size_t i = 0; i < sizeof(edges) / sizeof(edges[0]); ++i)
            memset(live + edges[i], 45 + (int)round, 7);
#ifdef __APPLE__
        int fds[2];
        ASSERT_EQ(0, pipe(fds));
        ASSERT_EQ(4, write(fds[1], "edge", 4));
        ASSERT_EQ(4, read(fds[0], live + (190 + round) * page - 2, 4));
        close(fds[0]);
        close(fds[1]);
#endif
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, first));
        ASSERT_EQ(0, memcmp(live, expected, size));
        ASSERT_TRUE(nmo_region_image_matches(region, first));
    }
#ifdef __APPLE__
    /* A search fork after a multi-band restore must also support new, local
     * dirty tracking. The child cannot enter the parent's dispatch runtime. */
    pid_t child = fork();
    ASSERT_TRUE(child >= 0);
    if (child == 0) {
        if (nmo_platform_can_dispatch_page_work() ||
            nmo_memory_region_restore(region, root) != NMO_OK)
            _exit(1);
        live[page] ^= 4;
        nmo_region_image_t *local = nmo_memory_region_capture_relative(region, root);
        if (!local)
            _exit(1);
        for (size_t i = 2; i < pages; i += 63)
            live[i * page] ^= 9;
        bool restored = nmo_memory_region_restore(region, local) == NMO_OK &&
                        nmo_region_image_matches(region, local);
        nmo_region_image_destroy(local);
        _exit(restored ? 0 : 1);
    }
    int status;
    ASSERT_EQ(child, waitpid(child, &status, 0));
    ASSERT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    ASSERT_TRUE(nmo_region_image_matches(region, first));
#endif
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, root));
    ASSERT_TRUE(nmo_region_image_matches(region, root));
    nmo_region_image_destroy(first);
    nmo_region_image_destroy(root);
    nmo_memory_region_destroy(region);
    free(expected);
}

TEST(memory_region, shorter_child_can_regrow_after_switching_tracked_roots) {
    const size_t mib = 1024 * 1024;
    nmo_memory_region_t *r = nmo_memory_region_create(5 * mib);
    ASSERT_NOT_NULL(r);
    nmo_allocator_t *a = nmo_memory_region_get_allocator(r);
    unsigned char *head = nmo_alloc(a, 2 * mib, 64);
    ASSERT_NOT_NULL(head);
    head[0] = 17;
    nmo_region_image_t *initial = nmo_region_image_create(r);
    ASSERT_NOT_NULL(initial);
    size_t top = nmo_memory_region_used(r);
    nmo_region_image_track_root(initial);
    unsigned char *tail = nmo_alloc(a, mib, 64);
    ASSERT_NOT_NULL(tail);
    tail[mib - 1] = 42;
    nmo_region_image_t *base = nmo_region_image_create(r);
    ASSERT_NOT_NULL(base);
    nmo_region_image_track_root(base);
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(r, initial));
    nmo_region_image_destroy(initial);
    nmo_region_image_t *child = nmo_memory_region_capture_relative(r, base);
    ASSERT_NOT_NULL(child);
    ASSERT_EQ(NMO_OK, nmo_memory_region_prepare(r, base));
    nmo_memory_region_commit(r, base, child);
    ASSERT_TRUE(nmo_region_image_matches(r, base));
    for (int i = 0; i < 3; ++i) {
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(r, child));
        ASSERT_EQ(top, nmo_memory_region_used(r));
        ASSERT_TRUE(nmo_alloc(a, mib, 64) == tail);
        ASSERT_EQ(0, tail[mib - 1]);
        head[mib] = 23;
        tail[mib - 1] = 9;
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(r, base));
        ASSERT_TRUE(nmo_region_image_matches(r, base));
        ASSERT_EQ(0, head[mib]);
        ASSERT_EQ(42, tail[mib - 1]);
    }
    nmo_region_image_destroy(child);
    nmo_region_image_destroy(base);
    nmo_memory_region_destroy(r);
}

TEST(memory_region, tracking_a_small_root_releases_the_previous_overlay) {
    const size_t mib = 1024 * 1024;
    nmo_memory_region_t *region = nmo_memory_region_create(4 * mib);
    ASSERT_NOT_NULL(region);
    nmo_allocator_t *allocator = nmo_memory_region_get_allocator(region);
    unsigned char *large = nmo_alloc(allocator, 2 * mib, 64);
    ASSERT_NOT_NULL(large);
    large[mib] = 17;
    nmo_region_image_t *first = nmo_region_image_create(region);
    ASSERT_NOT_NULL(first);
    nmo_region_image_track_root(first);
    nmo_free(allocator, large);
    nmo_region_image_t *after_free = nmo_region_image_create(region);
    ASSERT_NOT_NULL(after_free);
    nmo_region_image_track_root(after_free);
    ASSERT_EQ(0u, nmo_memory_region_buffer_bytes(region));
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, first));
    ASSERT_EQ(17, large[mib]);
    nmo_region_image_destroy(after_free);
    nmo_region_image_destroy(first);
    nmo_memory_region_destroy(region);
}

/* Large blocks start on a patch line whatever came before them, so the lines a
 * frame's writes dirty do not depend on allocation order; small blocks keep
 * their own alignment. */
TEST(memory_region, large_blocks_start_on_a_patch_line) {
    nmo_memory_region_t *r = nmo_memory_region_create(512 * 1024);
    ASSERT_NOT_NULL(r);
    nmo_allocator_t *a = nmo_memory_region_get_allocator(r);
    for (size_t shift = 0; shift < 8; ++shift) {
        void *small_block = nmo_alloc(a, 24, 0);
        ASSERT_NOT_NULL(small_block);
        unsigned char *large = nmo_alloc(a, 1024, 0);
        ASSERT_NOT_NULL(large);
        ASSERT_EQ((uintptr_t)large % NMO_REGION_PATCH_LINE, 0u);
        unsigned char *explicit_page = nmo_alloc(a, 2048, 4096);
        ASSERT_NOT_NULL(explicit_page);
        ASSERT_EQ((uintptr_t)explicit_page % 4096u, 0u);
    }
    size_t misaligned = 0;
    for (size_t i = 0; i < 16; ++i) {
        void *small_block = nmo_alloc(a, 40, 0);
        ASSERT_NOT_NULL(small_block);
        if ((uintptr_t)small_block % NMO_REGION_PATCH_LINE != 0u)
            misaligned++;
    }
    ASSERT_TRUE(misaligned > 0u);
    nmo_memory_region_destroy(r);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(memory_region, growing_dirty_ranges_keep_unchanged_siblings);
#ifdef NMO_COW_ENABLED
REGISTER_TEST(memory_region, derived_layout_includes_clean_parent_pages_and_new_tails);
#endif
REGISTER_TEST(memory_region, large_blocks_start_on_a_patch_line);
REGISTER_TEST(memory_region, restores_allocations_and_free_list);
REGISTER_TEST(memory_region, busy_roots_discover_late_writes_after_other_roots_retire);
REGISTER_TEST(memory_region, root_probes_learn_late_writes_before_first_child);
REGISTER_TEST(memory_region, first_child_and_sparse_dirty_groups_restore_every_byte);
REGISTER_TEST(memory_region, tracking_a_small_root_releases_the_previous_overlay);
REGISTER_TEST(memory_region, shorter_child_can_regrow_after_switching_tracked_roots);
REGISTER_TEST(memory_region, patch_handles_empty_images_and_rejects_corrupt_payloads);
REGISTER_TEST(memory_region, sparse_tile_preserves_absolute_line_bits_after_a_clean_prefix);
REGISTER_TEST(memory_region, sparse_payload_keeps_line_order_after_clean_groups);
REGISTER_TEST(memory_region, sparse_pairs_preserve_odd_lines_and_clipped_tail);
REGISTER_TEST(memory_region, small_raw_patch_survives_scratch_reuse_and_compression_fallback);
REGISTER_TEST(memory_region, physics_word_matches_survive_partial_tails_and_window_wrap);
REGISTER_TEST(memory_region, large_physics_patch_retries_compression_without_losing_lines);
REGISTER_TEST(memory_region, large_engine_patch_retries_compression_without_losing_lines);
REGISTER_TEST(memory_region, large_engine_changes_keep_the_smaller_encoding);
REGISTER_TEST(memory_region, word_candidate_is_bounded_by_packed_line_bytes);
REGISTER_TEST(memory_region, paged_changes_survive_sibling_reuse_and_anchor_release);
REGISTER_TEST(memory_region, word_encoding_checks_every_control_and_literal_tail);
REGISTER_TEST(memory_region, sparse_patch_switches_siblings_with_different_watermarks);
REGISTER_TEST(memory_region, arbitrary_writes_rollback_after_saved_and_unsaved_transitions);
REGISTER_TEST(memory_region, sparse_capture_keeps_writes_across_bands_and_repeated_rollbacks);
TEST_MAIN_END()
