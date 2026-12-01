/**
 * @file test_io_memory.c
 * @brief Unit tests for memory IO operations
 */

#include "../test_framework.h"
#include "io/nmo_io_memory.h"

#include <limits.h>

TEST(io_memory, sparse_seek_write_zero_fills_gap) {
    nmo_io_interface_t *io = nmo_memory_io_open_write(0);
    ASSERT_NOT_NULL(io);

    uint8_t tail[2] = {0xABu, 0xCDu};
    int result = nmo_io_seek(io, 5, NMO_SEEK_SET);
    ASSERT_EQ(result, NMO_OK);

    result = nmo_io_write(io, tail, sizeof(tail));
    ASSERT_EQ(result, NMO_OK);

    size_t out_size = 0;
    const uint8_t *out_data = (const uint8_t *) nmo_memory_io_get_data(io, &out_size);
    ASSERT_NOT_NULL(out_data);
    ASSERT_EQ(out_size, 7u);
    ASSERT_EQ(out_data[0], 0u);
    ASSERT_EQ(out_data[1], 0u);
    ASSERT_EQ(out_data[2], 0u);
    ASSERT_EQ(out_data[3], 0u);
    ASSERT_EQ(out_data[4], 0u);
    ASSERT_EQ(out_data[5], 0xABu);
    ASSERT_EQ(out_data[6], 0xCDu);

    nmo_io_close(io);
}

TEST(io_memory, get_data_rejects_read_only_handle) {
    const uint8_t payload[4] = {1u, 2u, 3u, 4u};
    nmo_io_interface_t *io = nmo_memory_io_open_read(payload, sizeof(payload));
    ASSERT_NOT_NULL(io);

    size_t size = 999u;
    ASSERT_NULL(nmo_memory_io_get_data(io, &size));
    ASSERT_EQ(0u, size);

    nmo_io_close(io);
}

TEST(io_memory, seek_rejects_signed_overflow) {
    const uint8_t payload[4] = {1u, 2u, 3u, 4u};
    nmo_io_interface_t *rio = nmo_memory_io_open_read(payload, sizeof(payload));
    ASSERT_NOT_NULL(rio);

    ASSERT_EQ(NMO_OK, nmo_io_seek(rio, 2, NMO_SEEK_SET));
    ASSERT_NE(NMO_OK, nmo_io_seek(rio, INT64_MAX, NMO_SEEK_CUR));
    ASSERT_NE(NMO_OK, nmo_io_seek(rio, INT64_MAX, NMO_SEEK_END));
    ASSERT_NE(NMO_OK, nmo_io_seek(rio, INT64_MIN, NMO_SEEK_CUR));
    ASSERT_NE(NMO_OK, nmo_io_seek(rio, INT64_MIN, NMO_SEEK_END));
    ASSERT_EQ(2, nmo_io_tell(rio));
    nmo_io_close(rio);

    nmo_io_interface_t *wio = nmo_memory_io_open_write(0);
    ASSERT_NOT_NULL(wio);
    ASSERT_EQ(NMO_OK, nmo_io_write(wio, payload, sizeof(payload)));
    ASSERT_NE(NMO_OK, nmo_io_seek(wio, INT64_MAX, NMO_SEEK_CUR));
    ASSERT_NE(NMO_OK, nmo_io_seek(wio, INT64_MAX, NMO_SEEK_END));
    ASSERT_NE(NMO_OK, nmo_io_seek(wio, INT64_MIN, NMO_SEEK_CUR));
    ASSERT_NE(NMO_OK, nmo_io_seek(wio, INT64_MIN, NMO_SEEK_END));
    ASSERT_EQ(4, nmo_io_tell(wio));
    nmo_io_close(wio);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(io_memory, sparse_seek_write_zero_fills_gap);
    REGISTER_TEST(io_memory, get_data_rejects_read_only_handle);
    REGISTER_TEST(io_memory, seek_rejects_signed_overflow);
TEST_MAIN_END()
