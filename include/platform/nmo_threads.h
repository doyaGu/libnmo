/** @file nmo_threads.h Cross-platform mutex, condition variable and thread primitives. */

#ifndef NMO_PLATFORM_THREADS_PUBLIC_H
#define NMO_PLATFORM_THREADS_PUBLIC_H

#include "nmo_types.h"

#include <stdbool.h>

#ifdef _WIN32
#include <windows.h>
typedef SRWLOCK nmo_platform_mutex_t;
typedef CONDITION_VARIABLE nmo_platform_cond_t;
typedef HANDLE nmo_platform_thread_handle_t;
#else
#include <pthread.h>
typedef pthread_mutex_t nmo_platform_mutex_t;
typedef pthread_cond_t nmo_platform_cond_t;
typedef pthread_t nmo_platform_thread_handle_t;
#endif

#define NMO_THREADS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_THREADS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_platform_thread {
    nmo_platform_thread_handle_t handle;
    void (*entry)(void *);
    void *context;
} nmo_platform_thread_t;

NMO_API bool nmo_platform_mutex_init(nmo_platform_mutex_t *mutex);
NMO_API void nmo_platform_mutex_destroy(nmo_platform_mutex_t *mutex);
NMO_API void nmo_platform_mutex_lock(nmo_platform_mutex_t *mutex);
NMO_API void nmo_platform_mutex_unlock(nmo_platform_mutex_t *mutex);
NMO_API bool nmo_platform_cond_init(nmo_platform_cond_t *cond);
NMO_API void nmo_platform_cond_destroy(nmo_platform_cond_t *cond);
NMO_API void nmo_platform_cond_wait(nmo_platform_cond_t *cond, nmo_platform_mutex_t *mutex);
NMO_API void nmo_platform_cond_broadcast(nmo_platform_cond_t *cond);
NMO_API bool nmo_platform_thread_start(nmo_platform_thread_t *thread, void (*entry)(void *), void *context);
NMO_API void nmo_platform_thread_join(nmo_platform_thread_t *thread);

#ifdef __cplusplus
}
#endif

#endif /* NMO_PLATFORM_THREADS_PUBLIC_H */
