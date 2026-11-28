#include "threads.h"

#ifdef _WIN32
#include <process.h>

bool nmo_platform_mutex_init(nmo_platform_mutex_t *mutex) { InitializeSRWLock(mutex); return true; }
void nmo_platform_mutex_destroy(nmo_platform_mutex_t *mutex) { (void)mutex; }
void nmo_platform_mutex_lock(nmo_platform_mutex_t *mutex) { AcquireSRWLockExclusive(mutex); }
void nmo_platform_mutex_unlock(nmo_platform_mutex_t *mutex) { ReleaseSRWLockExclusive(mutex); }
bool nmo_platform_cond_init(nmo_platform_cond_t *cond) { InitializeConditionVariable(cond); return true; }
void nmo_platform_cond_destroy(nmo_platform_cond_t *cond) { (void)cond; }
void nmo_platform_cond_wait(nmo_platform_cond_t *cond, nmo_platform_mutex_t *mutex)
{
    SleepConditionVariableSRW(cond, mutex, INFINITE, 0);
}
void nmo_platform_cond_broadcast(nmo_platform_cond_t *cond) { WakeAllConditionVariable(cond); }

static unsigned __stdcall thread_main(void *arg)
{
    nmo_platform_thread_t *thread = arg;
    thread->entry(thread->context);
    return 0;
}

bool nmo_platform_thread_start(nmo_platform_thread_t *thread, void (*entry)(void *), void *context)
{
    thread->entry = entry;
    thread->context = context;
    thread->handle = (HANDLE)_beginthreadex(NULL, 0, thread_main, thread, 0, NULL);
    return thread->handle != NULL;
}

void nmo_platform_thread_join(nmo_platform_thread_t *thread)
{
    WaitForSingleObject(thread->handle, INFINITE);
    CloseHandle(thread->handle);
}
#else
bool nmo_platform_mutex_init(nmo_platform_mutex_t *mutex) { return pthread_mutex_init(mutex, NULL) == 0; }
void nmo_platform_mutex_destroy(nmo_platform_mutex_t *mutex) { pthread_mutex_destroy(mutex); }
void nmo_platform_mutex_lock(nmo_platform_mutex_t *mutex) { pthread_mutex_lock(mutex); }
void nmo_platform_mutex_unlock(nmo_platform_mutex_t *mutex) { pthread_mutex_unlock(mutex); }
bool nmo_platform_cond_init(nmo_platform_cond_t *cond) { return pthread_cond_init(cond, NULL) == 0; }
void nmo_platform_cond_destroy(nmo_platform_cond_t *cond) { pthread_cond_destroy(cond); }
void nmo_platform_cond_wait(nmo_platform_cond_t *cond, nmo_platform_mutex_t *mutex) { pthread_cond_wait(cond, mutex); }
void nmo_platform_cond_broadcast(nmo_platform_cond_t *cond) { pthread_cond_broadcast(cond); }

static void *thread_main(void *arg)
{
    nmo_platform_thread_t *thread = arg;
    thread->entry(thread->context);
    return NULL;
}

bool nmo_platform_thread_start(nmo_platform_thread_t *thread, void (*entry)(void *), void *context)
{
    thread->entry = entry;
    thread->context = context;
    return pthread_create(&thread->handle, NULL, thread_main, thread) == 0;
}

void nmo_platform_thread_join(nmo_platform_thread_t *thread) { pthread_join(thread->handle, NULL); }
#endif
