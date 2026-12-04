/**
 * @file test_array.c
 * @brief Unit tests for allocator-backed nmo_array
 */

#include "nmo.h"
#include "test_framework.h"

#include <stdint.h>
#include <string.h>

typedef struct tracked_value {
    uint32_t id;
} tracked_value_t;

typedef struct tracked_lifecycle_counts {
    uint32_t copies;
    uint32_t disposals;
} tracked_lifecycle_counts_t;

static void tracked_lifecycle_copy(void *dest, const void *src, void *user_data) {
    memcpy(dest, src, sizeof(tracked_value_t));
    ((tracked_lifecycle_counts_t *)user_data)->copies++;
}

static void tracked_lifecycle_dispose(void *element, void *user_data) {
    (void)element;
    ((tracked_lifecycle_counts_t *)user_data)->disposals++;
}

static void tracked_value_copy(void *dest, const void *src, void *user_data) {
    if (dest == NULL || src == NULL) {
        return;
    }
    memcpy(dest, src, sizeof(tracked_value_t));
    if (user_data != NULL) {
        uint32_t *count = (uint32_t *)user_data;
        *count += 1u;
    }
}

static void tracked_value_dispose(void *element, void *user_data) {
    if (element == NULL || user_data == NULL) {
        return;
    }
    const tracked_value_t *value = (const tracked_value_t *)element;
    uint32_t *total = (uint32_t *)user_data;
    *total += value->id;
}

TEST(nmo_array, init_with_capacity) {
    nmo_array_t array;
    nmo_status_t result = nmo_array_init(&array, sizeof(uint32_t), 8, NULL);

    ASSERT_EQ(NMO_OK, result);
    ASSERT_NOT_NULL(array.data);
    ASSERT_EQ(0u, array.count);
    ASSERT_EQ(8u, array.capacity);
    ASSERT_EQ(sizeof(uint32_t), array.element_size);

    nmo_array_dispose(&array);
}

TEST(nmo_array, alloc_sets_initial_count) {
    nmo_array_t array;
    nmo_status_t result = nmo_array_alloc(&array, sizeof(uint16_t), 5, NULL);

    ASSERT_EQ(NMO_OK, result);
    ASSERT_NOT_NULL(array.data);
    ASSERT_EQ(5u, array.count);
    ASSERT_EQ(5u, array.capacity);
    ASSERT_EQ(sizeof(uint16_t), array.element_size);

    nmo_array_dispose(&array);
}

TEST(nmo_array, append_and_get) {
    nmo_array_t array;
    nmo_status_t result = nmo_array_init(&array, sizeof(uint32_t), 0, NULL);
    ASSERT_EQ(NMO_OK, result);

    for (uint32_t i = 0; i < 10; ++i) {
        NMO_ARRAY_APPEND(uint32_t, &array, i);
    }

    ASSERT_EQ(10u, array.count);
    ASSERT_TRUE(nmo_array_capacity(&array) >= array.count);

    uint32_t *front = nmo_array_front(&array);
    uint32_t *back = nmo_array_back(&array);
    ASSERT_NOT_NULL(front);
    ASSERT_NOT_NULL(back);
    ASSERT_EQ(0u, *front);
    ASSERT_EQ(9u, *back);

    for (uint32_t i = 0; i < array.count; ++i) {
        uint32_t *value = NMO_ARRAY_GET(uint32_t, &array, i);
        ASSERT_NOT_NULL(value);
        ASSERT_EQ(i, *value);
    }

    nmo_array_dispose(&array);
}

TEST(nmo_array, set_insert_remove_pop) {
    nmo_array_t array;
    nmo_array_init(&array, sizeof(uint32_t), 0, NULL);

    for (uint32_t i = 1; i <= 3; ++i) {
        nmo_array_append(&array, &i);
    }

    uint32_t replacement = 100;
    nmo_status_t result = nmo_array_set(&array, 1, &replacement);
    ASSERT_EQ(NMO_OK, result);

    uint32_t insert_value = 200;
    result = nmo_array_insert(&array, 1, &insert_value);
    ASSERT_EQ(NMO_OK, result);

    uint32_t removed = 0;
    result = nmo_array_remove(&array, 2, &removed);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(100u, removed);

    uint32_t popped = 0;
    result = nmo_array_pop(&array, &popped);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(3u, popped);

    uint32_t *values = (uint32_t *)array.data;
    ASSERT_EQ(1u, values[0]);
    ASSERT_EQ(200u, values[1]);

    nmo_array_dispose(&array);
}

TEST(nmo_array, append_array_and_extend) {
    nmo_array_t array;
    nmo_array_init(&array, sizeof(uint32_t), 0, NULL);

    uint32_t initial[] = {1, 2, 3};
    nmo_status_t result = nmo_array_append_array(&array, initial, 3);
    ASSERT_EQ(NMO_OK, result);

    void *block = NULL;
    result = nmo_array_extend(&array, 2, &block);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_NOT_NULL(block);

    uint32_t *extended = (uint32_t *)block;
    extended[0] = 4;
    extended[1] = 5;

    ASSERT_EQ(5u, array.count);
    for (uint32_t i = 0; i < array.count; ++i) {
        uint32_t *value = NMO_ARRAY_GET(uint32_t, &array, i);
        ASSERT_EQ(i + 1u, *value);
    }

    nmo_array_dispose(&array);
}

static void *record_rejected_size(void *user, size_t bytes, size_t alignment) {
    (void)alignment;
    *(size_t *)user = bytes;
    return NULL;
}

TEST(nmo_array, growth_near_the_byte_limit_requests_only_representable_sizes) {
    size_t requested = 0;
    nmo_allocator_t allocator = {.alloc = record_rejected_size, .user_data = &requested};
    nmo_array_t array;
    const size_t width = sizeof(uint32_t), limit = SIZE_MAX / width;
    ASSERT_EQ(NMO_OK, nmo_array_init(&array, width, 0, &allocator));
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_array_ensure_space(&array, limit + 1u));
    ASSERT_EQ(0u, requested);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_array_ensure_space(&array, limit));
    ASSERT_EQ(limit * width, requested);
    ASSERT_NULL(array.data);
    ASSERT_EQ(0u, array.count);
    ASSERT_EQ(0u, array.capacity);
    nmo_array_dispose(&array);
}

TEST(nmo_array, reserve_and_ensure_space) {
    nmo_array_t array;
    nmo_array_init(&array, sizeof(uint32_t), 0, NULL);

    nmo_status_t result = nmo_array_reserve(&array, 4);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(4u, array.capacity);

    for (uint32_t i = 0; i < 4; ++i) {
        nmo_array_append(&array, &i);
    }

    result = nmo_array_ensure_space(&array, 10);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_TRUE(array.capacity >= array.count + 10);

    nmo_array_dispose(&array);
}

TEST(nmo_array, lifecycle_callbacks) {
    nmo_array_t array;
    nmo_array_init(&array, sizeof(tracked_value_t), 0, NULL);

    uint32_t disposed_total = 0;
    nmo_container_lifecycle_t lifecycle = {
        .dispose = tracked_value_dispose,
        .user_data = &disposed_total
    };
    nmo_array_set_lifecycle(&array, &lifecycle);

    for (uint32_t i = 1; i <= 3; ++i) {
        tracked_value_t value = {.id = i};
        nmo_array_append(&array, &value);
    }

    nmo_array_clear(&array);
    ASSERT_EQ(6u, disposed_total);
    ASSERT_EQ(0u, array.count);

    nmo_array_dispose(&array);
}

TEST(nmo_array, removal_copies_output_before_dispose) {
    nmo_array_t array;
    ASSERT_EQ(NMO_OK, nmo_array_init(&array, sizeof(tracked_value_t), 2, NULL));

    tracked_lifecycle_counts_t counts = {0};
    nmo_container_lifecycle_t lifecycle = {
        .copy = tracked_lifecycle_copy,
        .dispose = tracked_lifecycle_dispose,
        .user_data = &counts
    };
    nmo_array_set_lifecycle(&array, &lifecycle);

    tracked_value_t first = {11}, second = {22}, out = {0};
    ASSERT_EQ(NMO_OK, nmo_array_append(&array, &first));
    ASSERT_EQ(NMO_OK, nmo_array_append(&array, &second));
    ASSERT_EQ(2u, counts.copies);

    ASSERT_EQ(NMO_OK, nmo_array_remove(&array, 0, &out));
    ASSERT_EQ(11u, out.id);
    ASSERT_EQ(3u, counts.copies);
    ASSERT_EQ(1u, counts.disposals);

    ASSERT_EQ(NMO_OK, nmo_array_pop(&array, &out));
    ASSERT_EQ(22u, out.id);
    ASSERT_EQ(4u, counts.copies);
    ASSERT_EQ(2u, counts.disposals);
    nmo_array_dispose(&array);
}

TEST(nmo_array, set_data_and_clone) {
    nmo_array_t array;
    nmo_array_init(&array, sizeof(uint32_t), 0, NULL);

    uint32_t values[3] = {42, 43, 44};
    size_t bytes = sizeof(values);
    uint32_t *data = nmo_alloc(&array.allocator, bytes, sizeof(uint32_t));
    ASSERT_NOT_NULL(data);
    memcpy(data, values, bytes);

    nmo_status_t result = nmo_array_set_data(&array, data, 3);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(3u, array.count);
    ASSERT_EQ(3u, array.capacity);

    nmo_array_t clone;
    result = nmo_array_clone(&array, &clone, NULL);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(array.count, clone.count);
    ASSERT_TRUE(memcmp(array.data, clone.data, bytes) == 0);

    nmo_array_dispose(&clone);
    nmo_array_dispose(&array);
}

TEST(nmo_array, clone_preserves_lifecycle_copy) {
    nmo_array_t array;
    nmo_array_init(&array, sizeof(tracked_value_t), 0, NULL);

    tracked_value_t values[] = {{1}, {2}, {3}};
    nmo_array_append_array(&array, values, 3);

    uint32_t copy_count = 0;
    nmo_container_lifecycle_t lifecycle = {
        .copy = tracked_value_copy,
        .user_data = &copy_count
    };
    nmo_array_set_lifecycle(&array, &lifecycle);

    nmo_array_t clone;
    nmo_status_t result = nmo_array_clone(&array, &clone, NULL);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(3u, copy_count);

    tracked_value_t extra = {99};
    result = nmo_array_append(&clone, &extra);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(4u, copy_count);

    nmo_array_dispose(&clone);
    nmo_array_dispose(&array);
}

TEST(nmo_array, keeps_a_pointer_to_its_hooks) {
    static const nmo_container_lifecycle_t hooks = {
        .copy = tracked_value_copy,
    };
    nmo_array_t array;
    ASSERT_EQ(NMO_OK, nmo_array_init(&array, sizeof(tracked_value_t), 0, NULL));
    ASSERT_NULL(array.lifecycle);
    nmo_array_set_lifecycle(&array, &hooks);
    ASSERT_EQ(&hooks, array.lifecycle);

    /* A clone points to the same hooks. */
    nmo_array_t clone;
    ASSERT_EQ(NMO_OK, nmo_array_clone(&array, &clone, NULL));
    ASSERT_EQ(&hooks, clone.lifecycle);

    nmo_array_set_lifecycle(&array, NULL);
    ASSERT_NULL(array.lifecycle);
    nmo_array_dispose(&clone);
    nmo_array_dispose(&array);
}

TEST(nmo_array, swap_resize_and_shrink) {
    nmo_array_t first, second;
    nmo_array_init(&first, sizeof(uint32_t), 0, NULL);
    nmo_array_init(&second, sizeof(uint32_t), 0, NULL);

    uint32_t a_values[] = {10, 20};
    uint32_t b_values[] = {1, 2, 3};
    nmo_array_append_array(&first, a_values, 2);
    nmo_array_append_array(&second, b_values, 3);

    nmo_status_t result = nmo_array_swap(&first, &second);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(3u, first.count);
    ASSERT_EQ(2u, second.count);

    result = nmo_array_resize(&first, 5);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(5u, first.count);
    uint32_t *grown = NMO_ARRAY_GET(uint32_t, &first, 4);
    ASSERT_NOT_NULL(grown);
    ASSERT_EQ(0u, *grown);

    result = nmo_array_shrink_to_fit(&first);
    ASSERT_EQ(NMO_OK, result);
    ASSERT_EQ(first.capacity, first.count);

    nmo_array_dispose(&first);
    nmo_array_dispose(&second);
}

TEST(nmo_array, invalid_arguments) {
    nmo_array_t array;
    nmo_array_init(&array, sizeof(uint32_t), 0, NULL);

    uint32_t value = 1;
    nmo_status_t result = nmo_array_set(&array, 0, &value);
    ASSERT_NE(NMO_OK, result);

    result = nmo_array_insert(&array, 0, NULL);
    ASSERT_NE(NMO_OK, result);

    result = nmo_array_remove(&array, 0, NULL);
    ASSERT_NE(NMO_OK, result);

    result = nmo_array_pop(&array, NULL);
    ASSERT_NE(NMO_OK, result);

    ASSERT_NULL(nmo_array_get(&array, 0));
    ASSERT_NULL(nmo_array_front(&array));
    ASSERT_NULL(nmo_array_back(&array));

    nmo_array_dispose(&array);
}

static void *always_fail_alloc(void *user_data, size_t size, size_t alignment) {
    (void)user_data;
    (void)size;
    (void)alignment;
    return NULL;
}

static void noop_free(void *user_data, void *ptr) {
    (void)user_data;
    (void)ptr;
}

TEST(nmo_array, zero_initialized_reserve_push_and_reuse) {
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking;
    nmo_allocator_t tracked = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);
    nmo_allocator_t fail_alloc = {.alloc = always_fail_alloc, .free = noop_free};

    /* Failed first grow from zero-initialized state must not latch the failing allocator. */
    nmo_array_t oom_arr = {0};
    ASSERT_FALSE(NMO_ARRAY_RESERVE(uint32_t, &oom_arr, 4u, &fail_alloc));
    ASSERT_EQ(0u, oom_arr.element_size);
    ASSERT_TRUE(oom_arr.allocator.alloc == NULL);
    uint32_t *oom_slot = NULL;
    ASSERT_FALSE(NMO_ARRAY_PUSH(&oom_arr, &fail_alloc, oom_slot));
    ASSERT_NULL(oom_slot);
    ASSERT_EQ(0u, oom_arr.element_size);
    ASSERT_TRUE(oom_arr.allocator.alloc == NULL);
    ASSERT_TRUE(NMO_ARRAY_PUSH(&oom_arr, &tracked, oom_slot));
    ASSERT_NOT_NULL(oom_slot);
    *oom_slot = 99u;
    ASSERT_EQ(99u, NMO_ARRAY_DATA(uint32_t, &oom_arr)[0]);
    nmo_array_dispose(&oom_arr);
    ASSERT_EQ(0u, stats.current_bytes);

    nmo_array_t array = {0};
    ASSERT_TRUE(NMO_ARRAY_RESERVE(uint32_t, &array, 0u, &tracked));
    ASSERT_EQ(sizeof(uint32_t), array.element_size);
    ASSERT_EQ(0u, array.count);
    ASSERT_EQ(0u, array.capacity);

    /* Fast path should reject mismatched element sizes cleanly. */
    ASSERT_FALSE(NMO_ARRAY_RESERVE(uint64_t, &array, 4u, &tracked));
    uint64_t *wrong_slot = NULL;
    ASSERT_FALSE(NMO_ARRAY_PUSH(&array, &tracked, wrong_slot));
    ASSERT_NULL(wrong_slot);

    for (uint32_t i = 0; i < 16u; ++i) {
        uint32_t *slot = NULL;
        ASSERT_TRUE(NMO_ARRAY_PUSH(&array, &tracked, slot));
        ASSERT_NOT_NULL(slot);
        ASSERT_EQ(0u, *slot);
        *slot = i + 10u;
    }
    ASSERT_EQ(16u, array.count);
    ASSERT_TRUE(array.capacity >= 16u);
    ASSERT_TRUE(stats.current_bytes > 0u);
    for (uint32_t i = 0; i < 16u; ++i) {
        ASSERT_EQ(i + 10u, NMO_ARRAY_DATA(uint32_t, &array)[i]);
    }

    nmo_array_dispose(&array);
    ASSERT_EQ(0u, stats.current_bytes);

    /* Failed rebind after dispose must not corrupt the previously stored allocator. */
    ASSERT_FALSE(NMO_ARRAY_RESERVE(uint32_t, &array, 4u, &fail_alloc));
    ASSERT_TRUE(array.allocator.alloc == tracked.alloc);

    /* Reusable after dispose with the previously configured element size & allocator. */
    ASSERT_TRUE(NMO_ARRAY_RESERVE(uint32_t, &array, 10u, &tracked));
    ASSERT_TRUE(array.capacity >= 10u);
    uint32_t *again = NULL;
    ASSERT_TRUE(NMO_ARRAY_PUSH(&array, &tracked, again));
    ASSERT_NOT_NULL(again);
    *again = 42u;
    ASSERT_EQ(1u, array.count);
    ASSERT_EQ(42u, NMO_ARRAY_DATA(uint32_t, &array)[0]);
    nmo_array_dispose(&array);
    ASSERT_EQ(0u, stats.current_bytes);

    /* Default allocator (NULL) also works cleanly from zero-initialized state. */
    nmo_array_t heap_arr = {0};
    uint32_t *slot = NULL;
    ASSERT_TRUE(NMO_ARRAY_PUSH(&heap_arr, NULL, slot));
    ASSERT_NOT_NULL(slot);
    *slot = 7u;
    ASSERT_EQ(7u, NMO_ARRAY_DATA(uint32_t, &heap_arr)[0]);
    nmo_array_dispose(&heap_arr);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(nmo_array, init_with_capacity);
    REGISTER_TEST(nmo_array, alloc_sets_initial_count);
    REGISTER_TEST(nmo_array, append_and_get);
    REGISTER_TEST(nmo_array, set_insert_remove_pop);
    REGISTER_TEST(nmo_array, append_array_and_extend);
    REGISTER_TEST(nmo_array, reserve_and_ensure_space);
    REGISTER_TEST(nmo_array, growth_near_the_byte_limit_requests_only_representable_sizes);
    REGISTER_TEST(nmo_array, lifecycle_callbacks);
    REGISTER_TEST(nmo_array, removal_copies_output_before_dispose);
    REGISTER_TEST(nmo_array, set_data_and_clone);
    REGISTER_TEST(nmo_array, keeps_a_pointer_to_its_hooks);
    REGISTER_TEST(nmo_array, clone_preserves_lifecycle_copy);
    REGISTER_TEST(nmo_array, swap_resize_and_shrink);
    REGISTER_TEST(nmo_array, invalid_arguments);
    REGISTER_TEST(nmo_array, zero_initialized_reserve_push_and_reuse);
TEST_MAIN_END()
