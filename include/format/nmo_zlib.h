/**
 * @file nmo_zlib.h
 * @brief Decompression of the zlib streams Virtools files hold.
 */

#ifndef NMO_ZLIB_H
#define NMO_ZLIB_H

#include "nmo_types.h"
#include "core/nmo_error.h"

#define NMO_ZLIB_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ZLIB_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Decompress a standard RFC 1950 zlib stream into dst.
 *
 * nmo_inflate_size_possible() (core/nmo_utils.h) tells whether a declared
 * size is worth allocating.
 *
 * @param dst      Destination buffer.
 * @param dst_len  In: capacity of dst; Out: decompressed byte length. Left
 *                 unchanged on error, though dst may hold partial output.
 * @param src      Compressed bytes.
 * @param src_len  Compressed byte length.
 * @return NMO_OK, NMO_ERR_INVALID_ARGUMENT for a NULL buffer, NMO_ERR_NOMEM,
 *         or NMO_ERR_DECOMPRESSION_FAILED when the stream is invalid or
 *         truncated or does not fit in dst.
 */
NMO_API nmo_status_t nmo_zlib_uncompress(uint8_t *dst, size_t *dst_len,
                                         const uint8_t *src, size_t src_len);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ZLIB_H */
