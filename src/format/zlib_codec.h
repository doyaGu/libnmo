/**
 * @file zlib_codec.h
 * @brief Internal zlib compression, decompression, and Adler-32 codec wrapper.
 *
 * Uses system zlib (with deterministic fixed-block parallel deflate for large
 * buffers) when available, falling back seamlessly to bundled miniz otherwise.
 */

#ifndef NMO_FORMAT_ZLIB_CODEC_H
#define NMO_FORMAT_ZLIB_CODEC_H

#include <stddef.h>
#include <stdint.h>

/**
 * @brief Upper bound on compressed byte count for nmo_zlib_compress().
 */
size_t nmo_zlib_compress_bound(size_t src_size);

/**
 * @brief Compress src[0..src_len) into a standard RFC 1950 zlib stream in dst.
 * @param dst      Destination buffer.
 * @param dst_len  In: capacity of dst; Out: compressed byte length.
 * @param src      Source bytes.
 * @param src_len  Source byte length.
 * @param level    Compression level (-1 for default 6, or 0..9).
 * @return 0 on success, non-zero on error.
 */
int nmo_zlib_compress(uint8_t *dst, size_t *dst_len,
                      const uint8_t *src, size_t src_len,
                      int level);

/**
 * @brief Decompress a standard RFC 1950 zlib stream into dst.
 * @param dst      Destination buffer.
 * @param dst_len  In: capacity of dst; Out: decompressed byte length.
 * @param src      Compressed bytes.
 * @param src_len  Compressed byte length.
 * @return 0 on success, non-zero on error.
 */
int nmo_zlib_uncompress(uint8_t *dst, size_t *dst_len,
                        const uint8_t *src, size_t src_len);

/**
 * @brief Update an Adler-32 checksum over buf[0..len).
 *
 * When buf == NULL or len == 0, returns adler unchanged (preserving callers
 * that seed from 0 rather than 1 for Virtools file CRCs).
 */
uint32_t nmo_zlib_adler32(uint32_t adler, const uint8_t *buf, size_t len);

#endif /* NMO_FORMAT_ZLIB_CODEC_H */
