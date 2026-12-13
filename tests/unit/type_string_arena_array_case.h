/* This case uses the type_string suite's fixture and array descriptor. */
#pragma once

TEST(type_string, type_value_to_string_nmo_array_uses_array_count) {
    setup();

    ASSERT_EQ(NMO_OK, nmo_register_builtin_types(registry));
    const nmo_type_descriptor_t *type = NULL;
    ASSERT_EQ(NMO_OK, register_test_inline_array_type(&type));

    uint32_t items[] = {11u, 22u};
    test_inline_array_t value;
    memset(&value, 0, sizeof(value));
    value.total = 2;
    value.values.data = items;
    value.values.count = 2;
    value.values.capacity = 2;
    value.values.element_size = sizeof(items[0]);

    char buffer[128];
    nmo_status_t result = nmo_type_value_to_string(&value, type, registry, buffer, sizeof(buffer));
    ASSERT_EQ(NMO_OK, result);
    ASSERT_STR_EQ("{total=2, values=[2]}", buffer);
    size_t live_bytes = 0;
    nmo_allocator_t allocator = nmo_allocator_heap_counting(&live_bytes);
    nmo_arena_t *storage = nmo_arena_create(&allocator, 4096);
    ASSERT_NOT_NULL(storage);
    ASSERT_EQ(NMO_OK, nmo_type_struct_from_string_in_arena(
        &value, type, registry, "{total=3, values=[4, 5, 6]}", storage));
    ASSERT_EQ(3u, value.values.count);
    ASSERT_EQ(6u, ((uint32_t *)value.values.data)[2]);
    const bool arena_owned = nmo_arena_owns(storage, value.values.data);
    const size_t watermark = nmo_arena_bytes_used(storage);
    void *values = value.values.data;
    ASSERT_NE(NMO_OK, nmo_type_struct_from_string_in_arena(
        &value, type, registry, "{total=7, values=[1, 2, 3, 4, 5, 6, invalid]}", storage));
    ASSERT_EQ(watermark, nmo_arena_bytes_used(storage));
    ASSERT_EQ(3u, value.total);
    ASSERT_EQ(3u, value.values.count);
    ASSERT_TRUE(value.values.data == values);
    nmo_arena_destroy(storage);
    ASSERT_EQ((size_t)0, live_bytes);
    ASSERT_TRUE(arena_owned);

    teardown();
}
