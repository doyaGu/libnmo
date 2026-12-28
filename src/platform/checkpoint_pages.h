/**
 * @file checkpoint_pages.h
 * @brief Address reservations and page tracking for the checkpoint region.
 *
 * The part of the platform layer that belongs to the engine component: only
 * src/region uses it, and checkpoint_pages.c compiles into nmo_engine
 * (NMO_ENABLE_CHECKPOINTS), so the core library holds none of it.
 */

#ifndef NMO_CHECKPOINT_PAGES_H
#define NMO_CHECKPOINT_PAGES_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __APPLE__
/* Darwin dispatch may only be used in the original process. */
bool nmo_platform_can_dispatch_page_work(void);
#endif
/* Page-aligned address reservation; committed pages keep their addresses until release. */
size_t nmo_platform_page_size(void);
void *nmo_platform_reserve_pages(size_t size);
bool nmo_platform_commit_pages(void *address, size_t size);
/* Disjoint page-aligned mappings, byte length may end within a page. */
void nmo_platform_copy_pages(void *to, const void *from, size_t size, size_t page);
typedef struct nmo_page_overlay nmo_page_overlay_t;
/* Same destination for the lifetime of the overlay. Forget it before releasing
 * its immutable source or destination. A NULL root forgets any source. */
void nmo_platform_restore_pages(nmo_page_overlay_t **state, void *to, const void *from, size_t size, size_t page);
/* Install tracking while the newly published sector root still equals the live region. */
void nmo_platform_track_root_pages(nmo_page_overlay_t **state, void *live, const void *root, size_t size, size_t page);
void nmo_platform_forget_overlay(nmo_page_overlay_t **state, const void *root);
/* Owner-thread view valid until the next capture or restore. NULL selects the full-scan path. */
const size_t *nmo_platform_capture_page_set(nmo_page_overlay_t **state, void *live, const void *root, size_t *length);
size_t nmo_platform_overlay_bytes(const nmo_page_overlay_t *state);
void nmo_platform_release_pages(void *address, size_t size);

#endif
