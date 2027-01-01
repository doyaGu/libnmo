#ifndef NMO_TEST_FAIL_ONCE_ALLOCATOR_H
#define NMO_TEST_FAIL_ONCE_ALLOCATOR_H

#include "core/nmo_allocator.h"

typedef struct {
    size_t calls;
    size_t fail_at;
} fail_once_state_t;

static void *fail_once_alloc(void *user, size_t bytes, size_t alignment)
{
    fail_once_state_t *state = user;
    if (++state->calls == state->fail_at) return NULL;
    nmo_allocator_t base = nmo_allocator_default();
    return base.alloc(base.user_data, bytes, alignment);
}

static void fail_once_free(void *user, void *ptr)
{
    (void)user;
    nmo_allocator_t base = nmo_allocator_default();
    base.free(base.user_data, ptr);
}

static nmo_allocator_t fail_once_allocator(fail_once_state_t *state)
{
    return nmo_allocator_custom(fail_once_alloc, fail_once_free, state);
}

#endif
