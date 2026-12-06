#include "platform.h"

#include <stdlib.h>
#include <string.h>

#ifdef __APPLE__
#include <assert.h>
#include <dispatch/dispatch.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/memory_entry.h>
#include <stdatomic.h>
#include <unistd.h>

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
    INDEX_PORTS = BAND_PAGES / LEAF_PAGES,
    ROOT_LANES = 4,
    MIN_PARALLEL_ROOT_PAGES = 1024,
    MAX_LANES = 6
};

typedef struct page_band {
    mach_vm_address_t shadow;
    mach_port_t entry, left[INDEX_PORTS];
    size_t private_pages;
} page_band_t;

struct nmo_page_overlay {
    const unsigned char *root;
    size_t length, page, band_count, hot_count;
    page_band_t *bands;
    size_t *slots; /* One-based index into packed_root and packed_live, zero for a cold page. */
    unsigned char *packed_root, *packed_live;
    pid_t pid;
    bool parallel, counted;
};

static bool use_parallel_dispatch(const nmo_page_overlay_t *o) {
    return o->parallel &&
           atomic_load_explicit(&g_active_overlays, memory_order_relaxed) < 4u;
}

static size_t band_size(const nmo_page_overlay_t *o, size_t index) {
    size_t unit = BAND_PAGES * o->page;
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

static nmo_page_overlay_t *create_overlay(const void *root, size_t length, size_t page) {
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
    o->band_count = (pages - 1) / BAND_PAGES + 1;
    o->bands = calloc(o->band_count, sizeof(*o->bands));
    o->slots = calloc(pages, sizeof(*o->slots));
    /* Darwin backs these address reservations on first touch. Published live
     * aliases keep their offsets as the working set grows. */
    o->packed_root = reserve_packed(length);
    o->packed_live = reserve_packed(length);
    if (o->bands && o->slots && o->packed_root && o->packed_live) {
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

static bool index_range(page_band_t *b, size_t index, size_t first, size_t pages, size_t page) {
    if (pages <= LEAF_PAGES)
        return true;
    size_t left = pages / 2;
    memory_object_size_t length = left * page;
    assert(index < INDEX_PORTS);
    if (mach_make_memory_entry_64(mach_task_self(), &length, first * page, VM_PROT_READ,
                                  &b->left[index], b->entry) != KERN_SUCCESS ||
        length != left * page)
        return false;
    return index_range(b, index * 2, first, left, page) &&
           index_range(b, index * 2 + 1, first + left, pages - left, page);
}

static bool install_band(nmo_page_overlay_t *o, unsigned char *live, size_t index, page_band_t *b) {
    size_t first = index * BAND_PAGES, offset = first * o->page, size = band_size(o, index);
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
    if (!index_range(b, 1, 0, size / o->page, o->page))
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
    return shadow_count(b->left[index], left, &count) && count <= private_pages &&
           private_pages - count <= pages - left &&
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
    if (!o->bands[0].entry) {
        /* Before the first child capture, all pages are COW from the sector root.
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
    if (use_parallel_dispatch(o) && o->band_count >= 2) {
        work.lanes = o->band_count + 1 < MAX_LANES ? o->band_count + 1 : MAX_LANES;
        /* A null queue inherits the caller's QoS (DISPATCH_APPLY_AUTO). */
        dispatch_apply_f(work.lanes, NULL, &work, restore_lane);
    } else {
        restore_lane(&work, 0);
    }
    for (size_t i = 0; i < work.lanes; ++i) {
        if (work.failed[i])
            return false;
    }
    return true;
}

static void mark_capture_range(void *context, size_t first, size_t pages, size_t private_pages) {
    (void)private_pages;
    memset((unsigned char *)context + first, 1, pages);
}

static bool capture_pages(nmo_page_overlay_t *o, unsigned char *live) {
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
            size_t dest = o->hot_count * o->page;
            memcpy(o->packed_root + dest, o->root + pos, o->page);
            memcpy(o->packed_live + dest, live + pos, o->page);
            o->slots[page] = ++o->hot_count;
        }
        release_band(o, i, b);
        if (!install_band(o, live, i, b)) {
            /* Installation can fail after replacing the cold view. Every
             * differing byte is staged and all unmarked pages still equal root. */
            for (size_t j = 0; j < pages; ++j) {
                size_t slot = o->slots[first + j];
                if (slot)
                    memmove(live + (first + j) * o->page, o->packed_live + (slot - 1) * o->page,
                            o->page);
            }
            return false;
        }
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
        *state = o = create_overlay(from, whole, page);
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
    if (size >= 1024 * 1024) {
        nmo_platform_restore_pages(state, live, root, size, page);
    } else {
        nmo_platform_forget_overlay(state, NULL);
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
            if (b->entry && o->pid == getpid())
                (void)shadow_count(b->entry, band_size(o, i) / o->page, &count);
            private_pages += count;
        }
        return nmo_platform_heap_bytes(o, sizeof(*o)) +
               nmo_platform_heap_bytes(o->bands, o->band_count * sizeof(*o->bands)) +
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
