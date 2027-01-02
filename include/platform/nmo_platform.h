/** @file nmo_platform.h Cross-platform OS file, clock and heap accounting primitives. */

#ifndef NMO_PLATFORM_PUBLIC_H
#define NMO_PLATFORM_PUBLIC_H

#include "nmo_types.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define NMO_PLATFORM_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_PLATFORM_API_TIER NMO_API_TIER_ADVANCED_C

#if defined(_MSC_VER)
#define NMO_THREAD_LOCAL __declspec(thread)
#elif defined(__cplusplus)
#define NMO_THREAD_LOCAL thread_local
#else
#define NMO_THREAD_LOCAL _Thread_local
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** Load a system TrueType face or NULL. Release with nmo_system_font_release. */
NMO_API unsigned char *nmo_system_font_file(const char *face, bool bold, bool italic);
/** Release bytes returned by nmo_system_font_file. */
NMO_API void nmo_system_font_release(unsigned char *data);

NMO_API bool nmo_platform_is_windows(void);
NMO_API bool nmo_platform_is_separator(char c);
/* Usable sizes for checkpoint accounting. Match the allocation family. */
NMO_API size_t nmo_platform_heap_bytes(const void *ptr, size_t requested);
NMO_API size_t nmo_platform_aligned_heap_bytes(const void *ptr, size_t requested, size_t alignment);
NMO_API bool nmo_platform_monotonic_ns(uint64_t *out);
NMO_API FILE *nmo_platform_fopen(const char *path, const char *mode);

#ifdef __cplusplus
}
#endif

#endif /* NMO_PLATFORM_PUBLIC_H */
