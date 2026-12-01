/**
 * @file test_allocator.c
 * @brief Unit tests for memory allocator
 */

#include "../test_framework.h"
#include "nmo.h"
#include "../../src/core/allocator_util.h"

/* Test definitions */
TEST(allocator, create_and_release) {
    nmo_allocator_t allocator = nmo_allocator_default();
    // The default allocator doesn't need explicit cleanup since it's a stack-allocated struct
    // Just verify it was created successfully
    ASSERT_TRUE(allocator.alloc != NULL);
    ASSERT_TRUE(allocator.free != NULL);
}

TEST(allocator, allocate_and_free) {
    nmo_allocator_t allocator = nmo_allocator_default();
    
    void *ptr = nmo_alloc(&allocator, 256, 8);
    ASSERT_NOT_NULL(ptr);
    
    nmo_free(&allocator, ptr);
}

TEST(allocator, realloc) {
    nmo_allocator_t allocator = nmo_allocator_default();
    
    void *ptr = nmo_alloc(&allocator, 128, 8);
    ASSERT_NOT_NULL(ptr);
    
    // Note: The current API doesn't have a realloc function
    // We'll simulate realloc by allocating new memory and copying
    void *new_ptr = nmo_alloc(&allocator, 256, 8);
    ASSERT_NOT_NULL(new_ptr);
    
    // Copy old data to new location (simplified for test)
    memcpy(new_ptr, ptr, 128);
    
    nmo_free(&allocator, ptr);
    nmo_free(&allocator, new_ptr);
}

/* Error condition tests */

TEST(allocator, null_allocator) {
    // Test allocation with NULL allocator
    void *ptr = nmo_alloc(NULL, 256, 8);
    ASSERT_NULL(ptr);  // Should return NULL for NULL allocator
    
    // Test freeing with NULL allocator (should not crash)
    nmo_free(NULL, ptr);  // Should handle gracefully
}

TEST(allocator, zero_size_allocation) {
    nmo_allocator_t allocator = nmo_allocator_default();
    
    // Test zero size allocation
    void *ptr = nmo_alloc(&allocator, 0, 8);
    // Behavior may vary - either NULL or a minimal allocation
    // We just verify it doesn't crash
    if (ptr != NULL) {
        nmo_free(&allocator, ptr);
    }
}

TEST(allocator, invalid_alignment) {
    nmo_allocator_t allocator = nmo_allocator_default();
    
    // Test non-power-of-2 alignment
    void *ptr = nmo_alloc(&allocator, 256, 3);  // 3 is not power of 2
    ASSERT_NULL(ptr);
    
    // Test zero alignment
    ptr = nmo_alloc(&allocator, 256, 0);  // 0 alignment
    ASSERT_NOT_NULL(ptr);
    nmo_free(&allocator, ptr);
}

TEST(allocator, null_pointer_free) {
    nmo_allocator_t allocator = nmo_allocator_default();
    
    // Test freeing NULL pointer (should not crash)
    nmo_free(&allocator, NULL);  // Should handle gracefully
}

TEST(allocator, custom_allocator_null_functions) {
    // Test creating custom allocator with NULL functions
    nmo_allocator_t allocator = nmo_allocator_custom(NULL, NULL, NULL);
    
    // Try to allocate - should fail gracefully
    void *ptr = nmo_alloc(&allocator, 256, 8);
    ASSERT_NULL(ptr);  // Should return NULL for NULL alloc function
    
    // Try to free - should not crash
    nmo_free(&allocator, ptr);
}

TEST(allocator, large_allocation_failure) {
    nmo_allocator_t allocator = nmo_allocator_default();
    
    // Test extremely large allocation that should fail
    void *ptr = nmo_alloc(&allocator, SIZE_MAX, 8);
    ASSERT_NULL(ptr);  // Should return NULL for allocation that's too large
    
    // Test large but reasonable allocation
    const size_t large_size = 1024 * 1024 * 1024;  // 1GB
    ptr = nmo_alloc(&allocator, large_size, 8);
    // This may succeed or fail depending on system memory
    // We just verify it doesn't crash
    if (ptr != NULL) {
        nmo_free(&allocator, ptr);
    }
}

TEST(allocator, storage_helpers_heap_and_allocator) {
    for (int mode = 0; mode < 2; mode++) {
        nmo_allocator_stats_t stats = {0};
        nmo_allocator_tracking_t tracking;
        nmo_allocator_t tracked = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);
        nmo_allocator_t *storage = mode == 0 ? NULL : &tracked;

        NMO_VEC(int) vec = {0};
        for (int i = 0; i < 20; i++) {
            int *slot = NULL;
            if (storage == NULL) {
                ASSERT_TRUE(NMO_VEC_PUSH(vec, slot));
            } else {
                ASSERT_TRUE(NMO_STORAGE_PUSH(storage, vec, slot));
            }
            ASSERT_NOT_NULL(slot);
            ASSERT_EQ(0, *slot);
            *slot = i + 1;
        }
        ASSERT_EQ(20u, vec.count);
        ASSERT_TRUE(vec.capacity >= 20u);
        for (int i = 0; i < 20; i++) {
            ASSERT_EQ(i + 1, vec.data[i]);
        }

        size_t cap_before = vec.capacity;
        ASSERT_TRUE(nmo_reserve_items(storage, (void **)&vec.data, vec.count, &vec.capacity, 5u, sizeof(int)));
        ASSERT_EQ(cap_before, vec.capacity);
        ASSERT_TRUE(nmo_storage_reserve(storage, (void **)&vec.data, &vec.capacity, cap_before + 10u, sizeof(int)));
        ASSERT_TRUE(vec.capacity >= cap_before + 10u);
        for (int i = 0; i < 20; i++) {
            ASSERT_EQ(i + 1, vec.data[i]);
        }

        ASSERT_FALSE(nmo_storage_reserve(storage, NULL, &vec.capacity, 1u, sizeof(int)));
        ASSERT_FALSE(nmo_storage_reserve(storage, (void **)&vec.data, NULL, 1u, sizeof(int)));
        ASSERT_FALSE(nmo_storage_reserve(storage, (void **)&vec.data, &vec.capacity, 1u, 0u));
        ASSERT_FALSE(nmo_storage_reserve(storage, (void **)&vec.data, &vec.capacity, SIZE_MAX, sizeof(int)));
        ASSERT_FALSE(nmo_reserve_items(storage, NULL, vec.count, &vec.capacity, 1u, sizeof(int)));
        ASSERT_FALSE(nmo_reserve_items(storage, (void **)&vec.data, vec.count, NULL, 1u, sizeof(int)));
        ASSERT_FALSE(nmo_reserve_items(storage, (void **)&vec.data, vec.count, &vec.capacity, 1u, 0u));
        ASSERT_FALSE(nmo_reserve_items(storage, (void **)&vec.data, vec.count, &vec.capacity, SIZE_MAX, sizeof(int)));
        nmo_storage_free(storage, vec.data);

        int *zeroed = nmo_storage_calloc(storage, 4u, sizeof(int));
        ASSERT_NOT_NULL(zeroed);
        for (size_t i = 0; i < 4u; i++) {
            ASSERT_EQ(0, zeroed[i]);
        }
        nmo_storage_free(storage, zeroed);

        char *prefix = nmo_storage_text(storage, "hello world", 5u);
        ASSERT_NOT_NULL(prefix);
        ASSERT_STR_EQ("hello", prefix);
        nmo_storage_free(storage, prefix);

        char *dup = nmo_storage_strdup(storage, "core");
        ASSERT_NOT_NULL(dup);
        ASSERT_STR_EQ("core", dup);
        nmo_storage_free(storage, dup);

        ASSERT_NULL(nmo_storage_text(storage, NULL, 3u));
        ASSERT_NULL(nmo_storage_text(storage, "a", SIZE_MAX));
        ASSERT_NULL(nmo_storage_strdup(storage, NULL));

        if (storage != NULL) {
            ASSERT_EQ(0u, stats.current_bytes);
        }
    }
}

TEST(allocator, heap_counting_tracks_bytes_and_alignment) {
    size_t bytes = 128u;
    nmo_allocator_t alloc = nmo_allocator_heap_counting(&bytes);

    ASSERT_NULL(nmo_alloc(&alloc, 0u, 16u));
    ASSERT_NULL(nmo_alloc(&alloc, 32u, 3u));
    ASSERT_EQ(128u, bytes);

    void *p1 = nmo_alloc(&alloc, 37u, 1u);
    void *p16 = nmo_alloc(&alloc, 64u, 16u);
    void *p64 = nmo_alloc(&alloc, 128u, 64u);
    ASSERT_NOT_NULL(p1);
    ASSERT_NOT_NULL(p16);
    ASSERT_NOT_NULL(p64);
    ASSERT_EQ(0u, (uintptr_t)p16 % 16u);
    ASSERT_EQ(0u, (uintptr_t)p64 % 64u);
    ASSERT_TRUE(bytes >= 128u + 37u + 64u + 128u);

    memset(p64, 0xA5, 128u);
    nmo_free(&alloc, p16);
    nmo_free(&alloc, p64);
    nmo_free(&alloc, p1);
    nmo_free(&alloc, NULL);
    ASSERT_EQ(128u, bytes);

    /* NULL byte counter still allocates aligned memory cleanly. */
    nmo_allocator_t uncounted = nmo_allocator_heap_counting(NULL);
    void *p = nmo_alloc(&uncounted, 48u, 32u);
    ASSERT_NOT_NULL(p);
    ASSERT_EQ(0u, (uintptr_t)p % 32u);
    nmo_free(&uncounted, p);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(allocator, create_and_release);
    REGISTER_TEST(allocator, allocate_and_free);
    REGISTER_TEST(allocator, realloc);
    REGISTER_TEST(allocator, null_allocator);
    REGISTER_TEST(allocator, zero_size_allocation);
    REGISTER_TEST(allocator, invalid_alignment);
    REGISTER_TEST(allocator, null_pointer_free);
    REGISTER_TEST(allocator, custom_allocator_null_functions);
    REGISTER_TEST(allocator, large_allocation_failure);
    REGISTER_TEST(allocator, storage_helpers_heap_and_allocator);
    REGISTER_TEST(allocator, heap_counting_tracks_bytes_and_alignment);
TEST_MAIN_END()
