/**
 * @file zlib_codec.c
 * @brief Internal zlib compression, decompression, and Adler-32 codec wrapper.
 */

#include "zlib_codec.h"
#include "../platform/platform.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#ifdef NMO_HAS_SYSTEM_ZLIB
#ifndef ZLIB_CONST
#define ZLIB_CONST
#endif
#include <zlib.h>
#include "platform/nmo_threads.h"
#else
#include <miniz.h>
#endif

#ifdef NMO_HAS_SYSTEM_ZLIB

/* Fixed-block parallel deflate thresholds.
 * Block layout depends solely on src_len (never on CPU core count) so the
 * compressed RFC 1950 byte stream is 100% deterministic across thread counts. */
#define NMO_ZLIB_PAR_THRESHOLD   (128u * 1024u)
#define NMO_ZLIB_PAR_DICT_SIZE   (32u * 1024u)
#define NMO_ZLIB_PAR_MAX_BLOCKS  256u
#define NMO_ZLIB_PAR_MAX_WORKERS 8u
#define NMO_ZLIB_ADLER_CHUNK     0x40000000u

static void parallel_block_plan(size_t src_size, size_t *out_block_size, size_t *out_nblocks)
{
    if (src_size < NMO_ZLIB_PAR_THRESHOLD) {
        *out_block_size = src_size;
        *out_nblocks = 1u;
        return;
    }

    size_t block_size;
    if (src_size < 512u * 1024u) {
        block_size = 64u * 1024u;
    } else if (src_size < 2u * 1024u * 1024u) {
        block_size = 128u * 1024u;
    } else if (src_size < 8u * 1024u * 1024u) {
        block_size = 256u * 1024u;
    } else {
        block_size = 512u * 1024u;
    }

    size_t nblocks = (src_size + block_size - 1u) / block_size;
    if (nblocks > NMO_ZLIB_PAR_MAX_BLOCKS) {
        block_size = (src_size + NMO_ZLIB_PAR_MAX_BLOCKS - 1u) / NMO_ZLIB_PAR_MAX_BLOCKS;
        block_size = (block_size + 4095u) & ~(size_t)4095u;
        nblocks = (src_size + block_size - 1u) / block_size;
    }

    *out_block_size = block_size;
    *out_nblocks = nblocks;
}

size_t nmo_zlib_compress_bound(size_t src_size)
{
    if (src_size > (size_t)ULONG_MAX) {
        return 0;
    }
    size_t base = (size_t)compressBound((uLong)src_size);
    size_t block_size = 0;
    size_t nblocks = 1;
    parallel_block_plan(src_size, &block_size, &nblocks);
    if (nblocks > 1u) {
        size_t extra = nblocks * 64u + 64u;
        if (base > SIZE_MAX - extra) {
            return 0;
        }
        base += extra;
    }
    return base;
}

typedef struct zlib_block_result {
    uint8_t *out;
    size_t out_len;
    size_t src_len;
    uLong adler;
    int ok;
} zlib_block_result_t;

typedef struct zlib_par_ctx {
    const uint8_t *src;
    size_t src_len;
    size_t block_size;
    size_t nblocks;
    int level;
    zlib_block_result_t *results;
    size_t next_block;
    int failed;
    nmo_platform_mutex_t lock;
    bool use_lock;
} zlib_par_ctx_t;

static void compress_single_block(const zlib_par_ctx_t *ctx, size_t idx)
{
    zlib_block_result_t *res = &ctx->results[idx];
    const size_t off = idx * ctx->block_size;
    const size_t len = (idx + 1u == ctx->nblocks) ? (ctx->src_len - off) : ctx->block_size;
    const bool is_last = (idx + 1u == ctx->nblocks);

    res->src_len = len;
    res->out = NULL;
    res->out_len = 0;
    res->adler = 1u;
    res->ok = 0;

    if (len > (size_t)UINT_MAX) {
        return;
    }

    z_stream strm;
    memset(&strm, 0, sizeof(strm));
    if (deflateInit2(&strm, ctx->level, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return;
    }

    if (idx > 0u) {
        const size_t dict_len = off < NMO_ZLIB_PAR_DICT_SIZE ? off : NMO_ZLIB_PAR_DICT_SIZE;
        if (deflateSetDictionary(&strm, ctx->src + (off - dict_len), (uInt)dict_len) != Z_OK) {
            deflateEnd(&strm);
            return;
        }
    }

    size_t out_cap = (size_t)deflateBound(&strm, (uLong)len) + 32u;
    if (out_cap > (size_t)UINT_MAX) {
        deflateEnd(&strm);
        return;
    }

    uint8_t *buf = (uint8_t *)malloc(out_cap);
    if (buf == NULL) {
        deflateEnd(&strm);
        return;
    }

    strm.next_in = (z_const Bytef *)(ctx->src + off);
    strm.avail_in = (uInt)len;
    strm.next_out = buf;
    strm.avail_out = (uInt)out_cap;

    const int flush = is_last ? Z_FINISH : Z_SYNC_FLUSH;
    const int ret = deflate(&strm, flush);
    const size_t produced = (size_t)strm.total_out;
    const uInt remaining_in = strm.avail_in;
    deflateEnd(&strm);

    if ((is_last && ret != Z_STREAM_END) || (!is_last && (ret != Z_OK || remaining_in != 0u))) {
        free(buf);
        return;
    }

    res->out = buf;
    res->out_len = produced;
    res->adler = adler32(adler32(0L, Z_NULL, 0), ctx->src + off, (uInt)len);
    res->ok = 1;
}

static void parallel_worker_run(void *arg)
{
    zlib_par_ctx_t *ctx = (zlib_par_ctx_t *)arg;
    for (;;) {
        size_t idx = ctx->nblocks;
        if (ctx->use_lock) {
            nmo_platform_mutex_lock(&ctx->lock);
            if (!ctx->failed && ctx->next_block < ctx->nblocks) {
                idx = ctx->next_block++;
            }
            nmo_platform_mutex_unlock(&ctx->lock);
        } else {
            if (!ctx->failed && ctx->next_block < ctx->nblocks) {
                idx = ctx->next_block++;
            }
        }

        if (idx >= ctx->nblocks) {
            break;
        }

        compress_single_block(ctx, idx);
        if (!ctx->results[idx].ok) {
            if (ctx->use_lock) {
                nmo_platform_mutex_lock(&ctx->lock);
                ctx->failed = 1;
                nmo_platform_mutex_unlock(&ctx->lock);
            } else {
                ctx->failed = 1;
            }
            break;
        }
    }
}

static int compress_parallel_blocks(uint8_t *dst, size_t *dst_len,
                                    const uint8_t *src, size_t src_len,
                                    int eff_level, size_t block_size, size_t nblocks)
{
    zlib_block_result_t *results =
        (zlib_block_result_t *)calloc(nblocks, sizeof(zlib_block_result_t));
    if (results == NULL) {
        return Z_MEM_ERROR;
    }

    zlib_par_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.src = src;
    ctx.src_len = src_len;
    ctx.block_size = block_size;
    ctx.nblocks = nblocks;
    ctx.level = eff_level;
    ctx.results = results;

    unsigned cpus = nmo_platform_cpu_count();
    size_t workers = nblocks < (size_t)cpus ? nblocks : (size_t)cpus;
    if (workers > NMO_ZLIB_PAR_MAX_WORKERS) {
        workers = NMO_ZLIB_PAR_MAX_WORKERS;
    }

    nmo_platform_thread_t threads[NMO_ZLIB_PAR_MAX_WORKERS];
    size_t started = 0;

    if (workers > 1u && nmo_platform_mutex_init(&ctx.lock)) {
        ctx.use_lock = true;
        for (size_t i = 1u; i < workers; ++i) {
            if (nmo_platform_thread_start(&threads[started], parallel_worker_run, &ctx)) {
                started++;
            }
        }
    }

    parallel_worker_run(&ctx);

    for (size_t i = 0; i < started; ++i) {
        nmo_platform_thread_join(&threads[i]);
    }
    if (ctx.use_lock) {
        nmo_platform_mutex_destroy(&ctx.lock);
    }

    int status = Z_OK;
    size_t total_out = 6u; /* 2-byte zlib header + 4-byte Adler-32 trailer */
    if (ctx.failed) {
        status = Z_MEM_ERROR;
    } else {
        for (size_t i = 0; i < nblocks; ++i) {
            if (!results[i].ok || results[i].out_len > SIZE_MAX - total_out) {
                status = Z_MEM_ERROR;
                break;
            }
            total_out += results[i].out_len;
        }
    }

    if (status == Z_OK && total_out > *dst_len) {
        status = Z_BUF_ERROR;
    }

    if (status == Z_OK) {
        const unsigned flevel =
            (eff_level <= 1) ? 0u : (eff_level <= 5 ? 1u : (eff_level == 6 ? 2u : 3u));
        uint16_t hdr = (uint16_t)((0x78u << 8) | (flevel << 6));
        hdr = (uint16_t)(hdr + ((31u - (hdr % 31u)) % 31u));

        size_t pos = 0;
        dst[pos++] = (uint8_t)(hdr >> 8);
        dst[pos++] = (uint8_t)(hdr & 0xFFu);

        uLong combined_adler = results[0].adler;
        for (size_t i = 0; i < nblocks; ++i) {
            if (results[i].out_len > 0u) {
                memcpy(dst + pos, results[i].out, results[i].out_len);
                pos += results[i].out_len;
            }
            if (i > 0u) {
                combined_adler = adler32_combine(
                    combined_adler, results[i].adler, (z_off_t)results[i].src_len);
            }
        }

        dst[pos++] = (uint8_t)((combined_adler >> 24) & 0xFFu);
        dst[pos++] = (uint8_t)((combined_adler >> 16) & 0xFFu);
        dst[pos++] = (uint8_t)((combined_adler >> 8) & 0xFFu);
        dst[pos++] = (uint8_t)(combined_adler & 0xFFu);
        *dst_len = pos;
    }

    for (size_t i = 0; i < nblocks; ++i) {
        free(results[i].out);
    }
    free(results);
    return status;
}

int nmo_zlib_compress(uint8_t *dst, size_t *dst_len,
                      const uint8_t *src, size_t src_len,
                      int level)
{
    if (dst == NULL || dst_len == NULL || (src_len > 0u && src == NULL)) {
        return Z_STREAM_ERROR;
    }
    if (level < Z_DEFAULT_COMPRESSION || level > Z_BEST_COMPRESSION) {
        return Z_STREAM_ERROR;
    }
    if (src_len > (size_t)ULONG_MAX || *dst_len > (size_t)ULONG_MAX) {
        return Z_BUF_ERROR;
    }

    const int eff_level = (level == Z_DEFAULT_COMPRESSION) ? 6 : level;
    size_t block_size = 0;
    size_t nblocks = 1;
    parallel_block_plan(src_len, &block_size, &nblocks);

    /* Level 9 explicitly asks for maximum compression: avoid per-block
     * Z_SYNC_FLUSH Huffman resets and emit a single RFC 1950 stream.
     * Levels 1-8 keep deterministic fixed-block parallel deflate for speed. */
    if (eff_level > 0 && eff_level < 9 && nblocks > 1u && block_size <= (size_t)UINT_MAX) {
        int par_status = compress_parallel_blocks(
            dst, dst_len, src, src_len, eff_level, block_size, nblocks);
        if (par_status == Z_OK) {
            return 0;
        }
        return par_status;
    }

    uLongf out_len = (uLongf)*dst_len;
    int rc = compress2(dst, &out_len, src, (uLong)src_len, level);
    if (rc == Z_OK) {
        *dst_len = (size_t)out_len;
        return 0;
    }
    return rc;
}

nmo_status_t nmo_zlib_uncompress(uint8_t *dst, size_t *dst_len,
                                 const uint8_t *src, size_t src_len)
{
    if (dst == NULL || dst_len == NULL || (src_len > 0u && src == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (src_len > (size_t)ULONG_MAX || *dst_len > (size_t)ULONG_MAX) {
        return NMO_ERR_DECOMPRESSION_FAILED;
    }

    uLongf out_len = (uLongf)*dst_len;
    int rc = uncompress(dst, &out_len, src, (uLong)src_len);
    if (rc == Z_OK) {
        *dst_len = (size_t)out_len;
        return NMO_OK;
    }
    return rc == Z_MEM_ERROR ? NMO_ERR_NOMEM : NMO_ERR_DECOMPRESSION_FAILED;
}

uint32_t nmo_zlib_adler32(uint32_t adler, const uint8_t *buf, size_t len)
{
    if (buf == NULL || len == 0u) {
        return adler;
    }

    uLong cur = (uLong)adler;
    const uint8_t *p = buf;
    size_t rem = len;
    while (rem > 0u) {
        const size_t chunk = rem > NMO_ZLIB_ADLER_CHUNK ? NMO_ZLIB_ADLER_CHUNK : rem;
        cur = adler32(cur, p, (uInt)chunk);
        p += chunk;
        rem -= chunk;
    }
    return (uint32_t)cur;
}

#else /* Bundled miniz fallback */

size_t nmo_zlib_compress_bound(size_t src_size)
{
    if (src_size > (size_t)ULONG_MAX) {
        return 0;
    }
    return (size_t)mz_compressBound((mz_ulong)src_size);
}

int nmo_zlib_compress(uint8_t *dst, size_t *dst_len,
                      const uint8_t *src, size_t src_len,
                      int level)
{
    if (dst == NULL || dst_len == NULL || (src_len > 0u && src == NULL)) {
        return MZ_STREAM_ERROR;
    }
    if (level < MZ_DEFAULT_COMPRESSION || level > MZ_BEST_COMPRESSION) {
        return MZ_STREAM_ERROR;
    }
    if (src_len > (size_t)ULONG_MAX || *dst_len > (size_t)ULONG_MAX) {
        return MZ_BUF_ERROR;
    }

    mz_ulong out_len = (mz_ulong)*dst_len;
    int rc = mz_compress2(dst, &out_len, src, (mz_ulong)src_len, level);
    if (rc == MZ_OK) {
        *dst_len = (size_t)out_len;
        return 0;
    }
    return rc;
}

nmo_status_t nmo_zlib_uncompress(uint8_t *dst, size_t *dst_len,
                                 const uint8_t *src, size_t src_len)
{
    if (dst == NULL || dst_len == NULL || (src_len > 0u && src == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (src_len > (size_t)ULONG_MAX || *dst_len > (size_t)ULONG_MAX) {
        return NMO_ERR_DECOMPRESSION_FAILED;
    }

    mz_ulong out_len = (mz_ulong)*dst_len;
    int rc = mz_uncompress(dst, &out_len, src, (mz_ulong)src_len);
    if (rc == MZ_OK) {
        *dst_len = (size_t)out_len;
        return NMO_OK;
    }
    return rc == MZ_MEM_ERROR ? NMO_ERR_NOMEM : NMO_ERR_DECOMPRESSION_FAILED;
}

uint32_t nmo_zlib_adler32(uint32_t adler, const uint8_t *buf, size_t len)
{
    if (buf == NULL || len == 0u) {
        return adler;
    }
    return (uint32_t)mz_adler32((mz_ulong)adler, buf, len);
}

#endif /* NMO_HAS_SYSTEM_ZLIB */
