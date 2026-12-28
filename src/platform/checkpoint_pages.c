/* mmap's anonymous mappings */
#if defined(__linux__) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE
#endif

#include "checkpoint_pages.h"
#include "platform/nmo_platform.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

#ifdef __APPLE__
#include <assert.h>
#include <dispatch/dispatch.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/memory_entry.h>
#include <stdatomic.h>
#endif

#ifdef _WIN32
size_t nmo_platform_page_size(void)
{
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwPageSize;
}

void *nmo_platform_reserve_pages(size_t size)
{
    return VirtualAlloc(NULL, size, MEM_RESERVE, PAGE_NOACCESS);
}

bool nmo_platform_commit_pages(void *address, size_t size)
{
    return VirtualAlloc(address, size, MEM_COMMIT, PAGE_READWRITE) != NULL;
}

void nmo_platform_copy_pages(void *to, const void *from, size_t size, size_t page)
{
    (void)page;
    memcpy(to, from, size);
}

void nmo_platform_release_pages(void *address, size_t size)
{
    (void)size;
    VirtualFree(address, 0, MEM_RELEASE);
}
#else
size_t nmo_platform_page_size(void)
{
    long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? (size_t)size : 0;
}

void *nmo_platform_reserve_pages(size_t size)
{
#if defined(MAP_ANONYMOUS)
    void *address = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
#elif defined(MAP_ANON)
    void *address = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
#else
    int fd = open("/dev/zero", O_RDWR);
    if (fd == -1) return NULL;
    void *address = mmap(NULL, size, PROT_NONE, MAP_PRIVATE, fd, 0);
    close(fd);
#endif
    return address == MAP_FAILED ? NULL : address;
}

bool nmo_platform_commit_pages(void *address, size_t size)
{
    return mprotect(address, size, PROT_READ | PROT_WRITE) == 0;
}

void nmo_platform_copy_pages(void *to, const void *from, size_t size, size_t page)
{
#ifdef __APPLE__
    /* Mach can install copy-on-write mappings for whole pages of an immutable
     * root. Both the caller's address and subsequent private writes are preserved. */
    size_t whole = size / page * page;
    mach_vm_address_t dest = (mach_vm_address_t)(uintptr_t)to;
    vm_prot_t current, maximum;
    if (whole && mach_vm_remap(mach_task_self(), &dest, whole, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE,
                               mach_task_self(), (mach_vm_address_t)(uintptr_t)from, TRUE,
                               &current, &maximum, VM_INHERIT_COPY) == KERN_SUCCESS) {
        memcpy((unsigned char *)to + whole, (const unsigned char *)from + whole, size - whole);
        return;
    }
#else
    (void)page;
#endif
    memcpy(to, from, size);
}

void nmo_platform_release_pages(void *address, size_t size)
{
    munmap(address, size);
}
#endif

#ifdef __APPLE__
static pid_t page_worker_pid;

/* Record the loading process before a host can fork, even if the first
 * checkpoint will only be created in the child. libdispatch is not fork-safe. */
__attribute__((constructor)) static void remember_page_worker_process(void) {
    page_worker_pid = getpid();
}

bool nmo_platform_can_dispatch_page_work(void) {
    return page_worker_pid == getpid();
}

/* Avoid spawning nested GCD helper threads when multiple pool workers already
 * have active overlays saturating the CPU cores. Single-world runs keep GCD. */
static atomic_size_t g_active_overlays = 0;

/* The private page count belongs to a single shadow object. A child entry names
 * a contiguous subrange of that same object. A left count therefore determines
 * both halves of a dirty range on the world's quiescent owner thread. */
enum {
    BAND_PAGES = 512,
    LEAF_PAGES = 4,
    CAPTURE_LEAF_PAGES = 16,
    /* Smaller bands spread exact root probes across more lanes. */
    ROOT_BAND_PAGES = 256,
    INDEX_PORTS = ROOT_BAND_PAGES,
    ROOT_LANES = 4,
    MIN_PARALLEL_ROOT_PAGES = 1024,
    MAX_LANES = 6
};

_Static_assert(INDEX_PORTS >= BAND_PAGES / LEAF_PAGES, "child index must fit root storage");
_Static_assert(ROOT_BAND_PAGES <= BAND_PAGES, "child bands reuse the root allocation");

typedef struct page_band {
    mach_vm_address_t shadow;
    mach_port_t entry, left[INDEX_PORTS];
    size_t private_pages;
    size_t deferred_page_size;
    bool indexed;
    uint16_t dirty[ROOT_BAND_PAGES];
} page_band_t;

struct nmo_page_overlay {
    const unsigned char *root;
    size_t length, page, band_count, band_capacity, hot_count;
    page_band_t *bands;
    size_t *slots; /* Membership in indexed roots, one-based packed slot otherwise. */
    unsigned char *packed_root, *packed_live;
    pid_t pid;
    bool parallel, counted, probing;
};

static bool use_parallel_dispatch(const nmo_page_overlay_t *o) {
    return o->parallel &&
           atomic_load_explicit(&g_active_overlays, memory_order_relaxed) < 4u;
}

static size_t band_pages(const nmo_page_overlay_t *o) {
    return o->probing ? ROOT_BAND_PAGES : BAND_PAGES;
}

static size_t band_size(const nmo_page_overlay_t *o, size_t index) {
    size_t unit = band_pages(o) * o->page;
    size_t remaining = o->length - index * unit;
    return remaining < unit ? remaining : unit;
}

static void release_band(nmo_page_overlay_t *o, size_t index, page_band_t *b) {
    /* The private Mach port names and VM_INHERIT_NONE alias belong to the parent. */
    if (o->pid == getpid()) {
        for (size_t j = 1; j < INDEX_PORTS; ++j) {
            if (b->left[j])
                mach_port_deallocate(mach_task_self(), b->left[j]);
        }
        if (b->entry)
            mach_port_deallocate(mach_task_self(), b->entry);
        if (b->shadow)
            mach_vm_deallocate(mach_task_self(), b->shadow, band_size(o, index));
    }
    *b = (page_band_t){0};
}

static unsigned char *reserve_packed(size_t length) {
    unsigned char *p = nmo_platform_reserve_pages(length);
    if (p && !nmo_platform_commit_pages(p, length)) {
        nmo_platform_release_pages(p, length);
        p = NULL;
    }
    return p;
}

static nmo_page_overlay_t *create_overlay(const void *root, size_t length, size_t page,
                                          bool track_root) {
    assert(page && length >= page && length % page == 0 && (uintptr_t)root % page == 0);
    nmo_page_overlay_t *o = calloc(1, sizeof(*o));
    if (!o)
        return NULL;
    size_t pages = length / page;
    o->page = page;
    o->length = length;
    o->root = root;
    o->pid = getpid();
    o->parallel = nmo_platform_can_dispatch_page_work();
    /* A busy pool suppresses helper lanes, not page tracking. Otherwise
     * probe-only workers replace the entire mapping on every rollback. */
    o->probing = track_root && o->parallel;
    o->band_count = (pages - 1) / band_pages(o) + 1;
    o->band_capacity = o->band_count;
    o->bands = calloc(o->band_count, sizeof(*o->bands));
    o->slots = calloc(pages, sizeof(*o->slots));
    /* Darwin backs these address reservations on first touch. Published live
     * aliases keep their offsets as the working set grows. */
    if (!o->probing) {
        o->packed_root = reserve_packed(length);
        o->packed_live = reserve_packed(length);
    }
    if (o->bands && o->slots && (o->probing || (o->packed_root && o->packed_live))) {
        o->counted = true;
        atomic_fetch_add_explicit(&g_active_overlays, 1u, memory_order_relaxed);
        return o;
    }
    nmo_platform_forget_overlay(&o, NULL);
    return NULL;
}

static bool map_hot_range(unsigned char *live, const unsigned char *packed, size_t size) {
    vm_prot_t current, maximum;
    mach_vm_address_t address = (uintptr_t)live;
    return mach_vm_remap(mach_task_self(), &address, size, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE,
                         mach_task_self(), (uintptr_t)packed, FALSE, &current, &maximum,
                         VM_INHERIT_COPY) == KERN_SUCCESS;
}

static bool index_left(page_band_t *b, size_t index, size_t first, size_t left, size_t page) {
    memory_object_size_t length = left * page;
    assert(index < INDEX_PORTS);
    return mach_make_memory_entry_64(mach_task_self(), &length, first * page, VM_PROT_READ,
                                     &b->left[index], b->entry) == KERN_SUCCESS &&
           length == left * page;
}

static bool index_range(page_band_t *b, size_t index, size_t first, size_t pages,
                        size_t page, size_t leaf) {
    if (pages <= leaf)
        return true;
    size_t left = pages / 2;
    return index_left(b, index, first, left, page) &&
           index_range(b, index * 2, first, left, page, leaf) &&
           index_range(b, index * 2 + 1, first + left, pages - left, page, leaf);
}

static bool install_band(nmo_page_overlay_t *o, unsigned char *live, size_t index, page_band_t *b) {
    size_t first = index * band_pages(o);
    size_t offset = first * o->page, size = band_size(o, index);
    mach_port_t task = mach_task_self();
    mach_vm_address_t address = 0;
    vm_prot_t current, maximum, rw = VM_PROT_READ | VM_PROT_WRITE;
    if (mach_vm_remap(task, &address, size, 0, VM_FLAGS_ANYWHERE, task,
                      (uintptr_t)(o->root + offset), TRUE, &current, &maximum,
                      VM_INHERIT_NONE) != KERN_SUCCESS)
        return false;
    b->shadow = address;
    memory_object_size_t length = size;
    if (mach_make_memory_entry_64(task, &length, address, rw, &b->entry, MACH_PORT_NULL) !=
            KERN_SUCCESS ||
        length != size)
        return false;
    /* Parallel roots share the task's Mach port table. Create subrange
     * entries only on paths that actually split a partially dirty range.
     * Keep the full index for single-world first-rollback latency. */
    if (o->probing && !use_parallel_dispatch(o))
        b->deferred_page_size = o->page;
    else if (!index_range(b, 1, 0, size / o->page, o->page, o->probing ? 1 : LEAF_PAGES))
        return false;
    address = (uintptr_t)(live + offset);
    if (mach_vm_map(task, &address, size, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, b->entry, 0,
                    FALSE, rw, rw, VM_INHERIT_COPY) != KERN_SUCCESS)
        return false;
    size_t pages = size / o->page;
    for (size_t j = 0; j < pages;) {
        size_t start = j, slot = o->slots[first + j++];
        if (!slot)
            continue;
        while (j < pages && o->slots[first + j] == slot + j - start)
            ++j;
        if (!map_hot_range(live + (first + start) * o->page, o->packed_live + (slot - 1) * o->page,
                           (j - start) * o->page))
            return false;
    }
    return true;
}

static bool shadow_count(mach_port_t entry, size_t pages, size_t *result) {
    uint64_t resident, dirty, swapped;
    if (mach_memory_entry_get_page_counts(entry, &resident, &dirty, &swapped) != KERN_SUCCESS ||
        resident > pages || swapped > pages - resident || dirty > resident + swapped)
        return false;
    *result = (size_t)(resident + swapped);
    return true;
}

static bool split_range(page_band_t *b, size_t index, size_t first, size_t pages,
                        size_t private_pages, size_t *count) {
    size_t left = pages / 2;
    if (b->deferred_page_size && !b->left[index] &&
        !index_left(b, index, first, left, b->deferred_page_size))
        return false;
    return shadow_count(b->left[index], left, count) && *count <= private_pages &&
           private_pages - *count <= pages - left;
}

/* Enumerate only subranges with private resident or compressed pages. The
 * callback receives the exact count even when it covers a partially dirty leaf. */
typedef void (*visit_private_range_fn)(void *, size_t, size_t, size_t);

static bool visit_private_ranges(page_band_t *b, size_t index, size_t first, size_t pages,
                                 size_t private_pages, size_t leaf_pages,
                                 visit_private_range_fn visit, void *context) {
    if (!private_pages)
        return true;
    if (pages <= leaf_pages || private_pages == pages) {
        visit(context, first, pages, private_pages);
        return true;
    }
    size_t left = pages / 2, count;
    return split_range(b, index, first, pages, private_pages, &count) &&
           visit_private_ranges(b, index * 2, first, left, count, leaf_pages, visit, context) &&
           visit_private_ranges(b, index * 2 + 1, first + left, pages - left,
                                private_pages - count, leaf_pages, visit, context);
}

typedef struct restore_work {
    nmo_page_overlay_t *overlay;
    unsigned char *live;
    size_t lanes, first_dirty;
    bool failed[MAX_LANES];
} restore_work_t;

/* Build the single-page index while live still equals the new sector root.
 * Fault in the read-only view here so the first rollback pays only for writes. */
static void prepare_band(void *context, size_t lane) {
    restore_work_t *work = context;
    nmo_page_overlay_t *o = work->overlay;
    for (size_t i = lane; i < o->band_count; i += work->lanes) {
        if (!install_band(o, work->live, i, &o->bands[i])) {
            work->failed[lane] = true;
            return;
        }
        const volatile unsigned char *view = work->live + i * band_pages(o) * o->page;
        for (size_t j = 0; j < band_size(o, i); j += o->page)
            (void)view[j];
    }
}

static void remember_pages(void *context, size_t first, size_t pages, size_t count) {
    page_band_t *b = context;
    assert(count == pages && b->private_pages + pages <= ROOT_BAND_PAGES);
    (void)count;
    for (size_t j = first; j < first + pages; ++j)
        b->dirty[b->private_pages++] = (uint16_t)j;
}

/* A growing shadow preserves the sorted list for each unchanged subtree.
 * Only new private pages require further Mach queries. */
static bool extend_root(page_band_t *b, size_t index, size_t first, size_t pages,
                        size_t count, const uint16_t *old, size_t known) {
    if (count < known)
        return false;
    if (count == known) {
        if (known)
            memcpy(b->dirty + b->private_pages, old, known * sizeof(*old));
        b->private_pages += known;
        return true;
    }
    if (!known || count == pages)
        return visit_private_ranges(b, index, first, pages, count, 1, remember_pages, b);
    size_t left = pages / 2, left_count, prior_left = 0;
    if (!split_range(b, index, first, pages, count, &left_count))
        return false;
    while (prior_left < known && old[prior_left] < first + left)
        ++prior_left;
    return extend_root(b, index * 2, first, left, left_count, old, prior_left) &&
           extend_root(b, index * 2 + 1, first + left, pages - left, count - left_count,
                       old + prior_left, known - prior_left);
}

/* The indexed root shadow is non-purgeable and never remapped or
 * decommitted. Private pages only accumulate, even on same-value writes.
 * Count resident and compressed pages together. A decrease invalidates the
 * cache and sends the caller through the full-copy fallback. */
static bool refresh_root(page_band_t *b, size_t pages) {
    size_t count;
    if (!shadow_count(b->entry, pages, &count) || count < b->private_pages)
        return false;
    if (count == b->private_pages)
        return true;
    b->indexed = false;
    /* Discoveries can precede existing entries, so rebuild in a separate
     * output array while preserving the previous sorted order. */
    uint16_t old[ROOT_BAND_PAGES];
    size_t known = b->private_pages;
    memcpy(old, b->dirty, known * sizeof(*old));
    b->private_pages = 0;
    return extend_root(b, 1, 0, pages, count, old, known);
}

static void restore_root(void *context, size_t lane) {
    restore_work_t *work = context;
    nmo_page_overlay_t *o = work->overlay;
    for (size_t i = lane; i < o->band_count; i += work->lanes) {
        if (!refresh_root(&o->bands[i], band_size(o, i) / o->page)) {
            work->failed[lane] = true;
            return;
        }
        page_band_t *b = &o->bands[i];
        for (size_t j = 0; j < b->private_pages;) {
            size_t start = j, first = b->dirty[j++];
            while (j < b->private_pages && b->dirty[j] == first + j - start)
                ++j;
            size_t off = (i * ROOT_BAND_PAGES + first) * o->page;
            memcpy(work->live + off, o->root + off, (j - start) * o->page);
        }
    }
}

static bool run_lanes(restore_work_t *work, size_t jobs, void (*fn)(void *, size_t)) {
    nmo_page_overlay_t *o = work->overlay;
    if (use_parallel_dispatch(o) && o->band_count >= 2) {
        work->lanes = jobs < MAX_LANES ? jobs : MAX_LANES;
        dispatch_apply_f(work->lanes, NULL, work, fn);
    } else {
        work->lanes = 1;
        fn(work, 0);
    }
    for (size_t i = 0; i < work->lanes; ++i)
        if (work->failed[i])
            return false;
    return true;
}

static void pack_page(nmo_page_overlay_t *o, const unsigned char *live, size_t page) {
    size_t dest = o->hot_count * o->page;
    memcpy(o->packed_root + dest, o->root + page * o->page, o->page);
    memcpy(o->packed_live + dest, live + page * o->page, o->page);
    o->slots[page] = ++o->hot_count;
}

/* The exact root index already tracks every private page, including writes
 * that restored the old bytes. Keep the mapping and its Mach entries alive
 * across siblings. In this mode slots are membership bits, not aliases. */
static bool capture_root_pages(nmo_page_overlay_t *o) {
    for (size_t i = 0; i < o->band_count; ++i) {
        page_band_t *b = &o->bands[i];
        size_t previous = b->private_pages;
        if (!refresh_root(b, band_size(o, i) / o->page))
            return false;
        if (b->private_pages != previous || !b->indexed) {
            for (size_t j = 0; j < b->private_pages; ++j)
                o->slots[i * ROOT_BAND_PAGES + b->dirty[j]] = 1;
            b->indexed = true;
        }
    }
    return true;
}

static void restore_private_range(void *context, size_t first, size_t pages, size_t private_pages) {
    restore_work_t *work = context;
    nmo_page_overlay_t *o = work->overlay;
    bool full = private_pages == pages;
    for (size_t j = first; j < first + pages && private_pages; ++j) {
        if (o->slots[j])
            continue;
        size_t off = j * o->page;
        if (full || memcmp(work->live + off, o->root + off, o->page)) {
            memcpy(work->live + off, o->root + off, o->page);
            --private_pages;
        }
    }
    /* A private page can equal root after a producer writes back its old bytes. */
}

/* Known hot-page storage and each lane's cold-page range are disjoint. */
static void restore_lane(void *context, size_t lane) {
    restore_work_t *work = context;
    nmo_page_overlay_t *o = work->overlay;
    for (size_t job = lane; job <= o->band_count; job += work->lanes) {
        if (job == 0) {
            memcpy(o->packed_live, o->packed_root, o->hot_count * o->page);
        } else {
            size_t i = job - 1;
            if (i < work->first_dirty)
                continue;
            page_band_t *b = &o->bands[i];
            size_t pages = band_size(o, i) / o->page;
            if ((i != work->first_dirty && !shadow_count(b->entry, pages, &b->private_pages)) ||
                !visit_private_ranges(b, 1, i * BAND_PAGES, pages, b->private_pages, LEAF_PAGES,
                                      restore_private_range, work)) {
                work->failed[lane] = true;
                return;
            }
        }
    }
}

static void map_root_range(void *context, size_t lane) {
    restore_work_t *work = context;
    nmo_page_overlay_t *o = work->overlay;
    size_t pages = o->length / o->page;
    /* The page size is at least 4 KiB, so scaling the page count by four fits. */
    size_t begin = pages * lane / ROOT_LANES * o->page;
    size_t end = pages * (lane + 1) / ROOT_LANES * o->page;
    mach_vm_address_t target = (uintptr_t)(work->live + begin);
    vm_prot_t current, maximum;
    work->failed[lane] =
        mach_vm_remap(mach_task_self(), &target, end - begin, 0,
                      VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, mach_task_self(),
                      (uintptr_t)(o->root + begin), TRUE, &current, &maximum,
                      VM_INHERIT_COPY) != KERN_SUCCESS;
}

static bool restore_pages(nmo_page_overlay_t *o, unsigned char *live) {
    restore_work_t work = {.overlay = o, .live = live, .lanes = 1};
    if (o->probing)
        return run_lanes(&work, o->band_count, restore_root);
    if (!o->bands[0].entry) {
        /* Without a root index, replace the COW view until the first capture.
         * Range replacement also releases the old mapping's private pages. */
        if (use_parallel_dispatch(o) && o->length / o->page >= MIN_PARALLEL_ROOT_PAGES) {
            dispatch_apply_f(ROOT_LANES, NULL, &work, map_root_range);
            for (size_t i = 0; i < ROOT_LANES; ++i) {
                if (work.failed[i])
                    return false; /* The owner replaces the whole range after every lane joins. */
            }
            return true;
        }
        nmo_platform_copy_pages(live, o->root, o->length, o->page);
        return true;
    }
    /* Frames which touched only known hot pages need no helper threads. At the
     * first cold write, pass that count and the unchecked suffix to the lanes. */
    for (; work.first_dirty < o->band_count; ++work.first_dirty) {
        size_t i = work.first_dirty;
        page_band_t *b = &o->bands[i];
        if (!shadow_count(b->entry, band_size(o, i) / o->page, &b->private_pages))
            return false;
        if (b->private_pages)
            break;
    }
    if (work.first_dirty == o->band_count) {
        memcpy(o->packed_live, o->packed_root, o->hot_count * o->page);
        return true;
    }
    return run_lanes(&work, o->band_count + 1, restore_lane);
}

static void mark_capture_range(void *context, size_t first, size_t pages, size_t private_pages) {
    (void)private_pages;
    memset((unsigned char *)context + first, 1, pages);
}

static bool replace_band(nmo_page_overlay_t *o, unsigned char *live, size_t i) {
    page_band_t *b = &o->bands[i];
    release_band(o, i, b);
    if (install_band(o, live, i, b))
        return true;
    /* The cold view may already be installed. All differing bytes are staged. */
    size_t first = i * BAND_PAGES, pages = band_size(o, i) / o->page;
    for (size_t j = 0; j < pages; ++j) {
        size_t slot = o->slots[first + j];
        if (slot)
            memmove(live + (first + j) * o->page, o->packed_live + (slot - 1) * o->page,
                    o->page);
    }
    return false;
}

static bool capture_pages(nmo_page_overlay_t *o, unsigned char *live) {
    if (o->probing)
        return capture_root_pages(o);
    for (size_t i = 0; i < o->band_count; ++i) {
        page_band_t *b = &o->bands[i];
        size_t size = band_size(o, i), first = i * BAND_PAGES, pages = size / o->page;
        unsigned char candidates[BAND_PAGES];
        if (b->entry) {
            size_t private_pages;
            if (!shadow_count(b->entry, pages, &private_pages))
                return false;
            if (!private_pages) {
                b->private_pages = 0;
                continue;
            }
            memset(candidates, 0, pages);
            if (!visit_private_ranges(b, 1, 0, pages, private_pages, CAPTURE_LEAF_PAGES,
                                      mark_capture_range, candidates))
                return false;
        }
        int disposition[BAND_PAGES];
        mach_vm_size_t count = pages;
        mach_vm_address_t shadow = b->entry ? b->shadow : (uintptr_t)(live + first * o->page);
        bool hints = mach_vm_page_range_query(mach_task_self(), shadow, size,
                                              (uintptr_t)disposition, &count) == KERN_SUCCESS &&
                     count == pages;
        for (size_t j = 0; j < pages; ++j) {
            size_t page = first + j, pos = page * o->page;
            if (o->slots[page] || (b->entry && !candidates[j]))
                continue;
            /* A COW hint also catches writes which returned to the root value.
             * Compare the other candidates before replacing the band. */
            if (!(hints && (disposition[j] & VM_PAGE_QUERY_PAGE_COPIED)) &&
                !memcmp(live + pos, o->root + pos, o->page))
                continue;
            pack_page(o, live, page);
        }
        if (!replace_band(o, live, i))
            return false;
    }
    return true;
}
#endif

void nmo_platform_restore_pages(nmo_page_overlay_t **state, void *to, const void *from, size_t size,
                                size_t page) {
#ifdef __APPLE__
    size_t whole = size / page * page;
    nmo_page_overlay_t *o = *state;
    if (o && (o->root != from || o->length != whole || o->pid != getpid())) {
        nmo_platform_forget_overlay(state, NULL);
        o = NULL;
    }
    if (!o && whole >= 1024 * 1024 && page % 4096 == 0)
        *state = o = create_overlay(from, whole, page, false);
    if (o && restore_pages(o, to)) {
        memcpy((unsigned char *)to + whole, (const unsigned char *)from + whole, size - whole);
        return;
    }
    nmo_platform_forget_overlay(state, NULL);
#else
    (void)state;
#endif
    nmo_platform_copy_pages(to, from, size, page);
}

void nmo_platform_track_root_pages(nmo_page_overlay_t **state, void *live, const void *root,
                                   size_t size, size_t page) {
#ifdef __APPLE__
    nmo_platform_forget_overlay(state, NULL);
    if (size >= 1024 * 1024 && page % 4096 == 0) {
        size_t whole = size / page * page;
        nmo_page_overlay_t *o = *state = create_overlay(root, whole, page, true);
        restore_work_t work = {.overlay = o, .live = live};
        if (o && !o->probing) {
            /* Keep the existing COW path in a fork. */
            nmo_platform_restore_pages(state, live, root, size, page);
        } else if (o && !run_lanes(&work, o->band_count, prepare_band)) {
            /* Every installed band still equals root, even on partial success. */
            nmo_platform_forget_overlay(state, NULL);
        }
    }
#else
    (void)state;
    (void)live;
    (void)root;
    (void)size;
    (void)page;
#endif
}

void nmo_platform_forget_overlay(nmo_page_overlay_t **state, const void *root) {
#ifdef __APPLE__
    nmo_page_overlay_t *o = *state;
    if (!o || (root && root != o->root))
        return;
    if (o->counted && o->pid == getpid())
        atomic_fetch_sub_explicit(&g_active_overlays, 1u, memory_order_relaxed);
    if (o->bands)
        for (size_t i = 0; i < o->band_count; ++i)
            release_band(o, i, &o->bands[i]);
    if (o->packed_root)
        nmo_platform_release_pages(o->packed_root, o->length);
    if (o->packed_live)
        nmo_platform_release_pages(o->packed_live, o->length);
    free(o->bands);
    free(o->slots);
    free(o);
    *state = NULL;
#else
    (void)state;
    (void)root;
#endif
}

size_t nmo_platform_overlay_bytes(const nmo_page_overlay_t *o) {
#ifdef __APPLE__
    if (o) {
        size_t private_pages = 0;
        for (size_t i = 0; i < o->band_count; ++i) {
            const page_band_t *b = &o->bands[i];
            size_t count = b->private_pages;
            /* Callers ask right after a capture or restore, which has just
             * counted an indexed root. Only the other layout needs a query. */
            if (!o->probing && b->entry && o->pid == getpid())
                (void)shadow_count(b->entry, band_size(o, i) / o->page, &count);
            private_pages += count;
        }
        return nmo_platform_heap_bytes(o, sizeof(*o)) +
               nmo_platform_heap_bytes(o->bands, o->band_capacity * sizeof(*o->bands)) +
               nmo_platform_heap_bytes(o->slots, o->length / o->page * sizeof(*o->slots)) +
               (2 * o->hot_count + private_pages) * o->page;
    }
#else
    (void)o;
#endif
    return 0;
}

const size_t *nmo_platform_capture_page_set(nmo_page_overlay_t **state, void *live,
                                            const void *root, size_t *length) {
#ifdef __APPLE__
    nmo_page_overlay_t *o = *state;
    if (o && o->root == root && o->pid == getpid()) {
        if (capture_pages(o, live)) {
            *length = o->length;
            return o->slots;
        }
        nmo_platform_forget_overlay(state, NULL);
    }
#else
    (void)state;
    (void)live;
    (void)root;
#endif
    *length = 0;
    return NULL;
}
