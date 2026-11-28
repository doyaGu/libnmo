#ifndef NMO_PLATFORM_THREADS_H
#define NMO_PLATFORM_THREADS_H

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

typedef struct nmo_platform_thread {
    nmo_platform_thread_handle_t handle;
    void (*entry)(void *);
    void *context;
} nmo_platform_thread_t;

bool nmo_platform_mutex_init(nmo_platform_mutex_t *mutex);
void nmo_platform_mutex_destroy(nmo_platform_mutex_t *mutex);
void nmo_platform_mutex_lock(nmo_platform_mutex_t *mutex);
void nmo_platform_mutex_unlock(nmo_platform_mutex_t *mutex);
bool nmo_platform_cond_init(nmo_platform_cond_t *cond);
void nmo_platform_cond_destroy(nmo_platform_cond_t *cond);
void nmo_platform_cond_wait(nmo_platform_cond_t *cond, nmo_platform_mutex_t *mutex);
void nmo_platform_cond_broadcast(nmo_platform_cond_t *cond);
bool nmo_platform_thread_start(nmo_platform_thread_t *thread, void (*entry)(void *), void *context);
void nmo_platform_thread_join(nmo_platform_thread_t *thread);

#endif
