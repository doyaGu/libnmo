/**
 * @file platform_posix.c
 * @brief The platform layer on POSIX systems: macOS, Linux, the BSDs.
 */

/* mkdtemp, fdatasync, fseeko, fileno, readlink, clock_gettime */
#if defined(__linux__) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE /* where Darwin declares mkdtemp */
#endif

#include "platform.h"

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <CoreFoundation/CFString.h>
#include <malloc/malloc.h>
#ifdef NMO_HAS_CHECKPOINTS
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif
#endif

#ifdef __linux__
#include <linux/fs.h>
#include <linux/magic.h>
#include <sys/ioctl.h>
#include <sys/vfs.h>
#include <locale.h>
#include <wchar.h>
#include <wctype.h>
#endif
#ifdef __GLIBC__
#include <malloc.h>
#endif

size_t nmo_platform_heap_bytes(const void *ptr, size_t requested)
{
    if (!ptr) return 0;
    (void)requested;
#ifdef __APPLE__
    return malloc_size(ptr);
#elif defined(__GLIBC__)
    return malloc_usable_size((void *)ptr);
#else
    return requested;
#endif
}

size_t nmo_platform_aligned_heap_bytes(const void *ptr, size_t requested, size_t alignment)
{
    (void)alignment;
    return nmo_platform_heap_bytes(ptr, requested);
}

/* A copy of `text`, malloc'ed to its size */
static char *platform_copy(const char *text)
{
    size_t length = strlen(text);
    char *copy = (char *)malloc(length + 1);
    if (copy != NULL) {
        memcpy(copy, text, length + 1);
    }
    return copy;
}

/* ---- Memory ---- */

#ifdef NMO_HAS_CHECKPOINTS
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

bool nmo_platform_is_windows(void)
{
    return false;
}

void *nmo_platform_aligned_alloc(size_t size, size_t alignment)
{
    /* malloc's own alignment covers the small ones */
    if (alignment <= sizeof(void *) * 2) {
        return malloc(size);
    }
    void *ptr = NULL;
    if (posix_memalign(&ptr, alignment, size) != 0) {
        return NULL;
    }
    return ptr;
}

void nmo_platform_aligned_free(void *ptr)
{
    free(ptr);
}

/* ---- Time and processes ---- */

unsigned nmo_platform_cpu_count(void)
{
#if defined(__EMSCRIPTEN__)
    return 1u;
#elif defined(_SC_NPROCESSORS_ONLN)
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (unsigned)n : 1u;
#else
    return 1u;
#endif
}

bool nmo_platform_monotonic_ns(uint64_t *out)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0 || ts.tv_sec < 0)
        return false;
    const uint64_t billion = UINT64_C(1000000000);
    uint64_t seconds = (uint64_t)ts.tv_sec, nanos = (uint64_t)ts.tv_nsec;
    if (seconds > (UINT64_MAX - nanos) / billion)
        return false;
    *out = seconds * billion + nanos;
    return true;
}

void nmo_platform_sleep_ms(unsigned milliseconds)
{
    struct timespec remaining = {milliseconds / 1000, (long)(milliseconds % 1000) * 1000000L};
    while (nanosleep(&remaining, &remaining) == -1 && errno == EINTR) {
    }
}

uint64_t nmo_platform_ticks(void)
{
    uint64_t ns;
    return nmo_platform_monotonic_ns(&ns) ? ns : 0;
}

double nmo_platform_ticks_to_ms(uint64_t ticks)
{
    return (double)ticks / 1000000.0;
}

unsigned long nmo_platform_process_id(void)
{
    return (unsigned long)getpid();
}

#if defined(__APPLE__) && defined(NMO_HAS_CHECKPOINTS)
static pid_t page_worker_pid;

/* Record the loading process before a host can fork, even if the first
 * checkpoint will only be created in the child. libdispatch is not fork-safe. */
__attribute__((constructor)) static void remember_page_worker_process(void) {
    page_worker_pid = getpid();
}

bool nmo_platform_can_dispatch_page_work(void) {
    return page_worker_pid == getpid();
}
#endif

#if !defined(__EMSCRIPTEN__)
static bool platform_prepare_fork(void)
{
    struct sigaction ignored = {0};
    ignored.sa_handler = SIG_IGN;
    return fflush(stdout) == 0 && sigemptyset(&ignored.sa_mask) == 0 &&
           sigaction(SIGCHLD, &ignored, NULL) == 0;
}

nmo_platform_fork_result_t nmo_platform_fork(void)
{
    if (!platform_prepare_fork()) return NMO_PLATFORM_FORK_ERROR;
    const pid_t child = fork();
    if (child < 0) return NMO_PLATFORM_FORK_ERROR;
    return child == 0 ? NMO_PLATFORM_FORK_CHILD : NMO_PLATFORM_FORK_PARENT;
}

nmo_platform_fork_result_t nmo_platform_fork_batch(size_t count, size_t *child_index)
{
    if (count == 0) return NMO_PLATFORM_FORK_PARENT;
    int ended[2];
    if (!platform_prepare_fork() || pipe(ended) != 0) return NMO_PLATFORM_FORK_ERROR;

    int failure = 0;
    for (size_t i = 0; i < count; i++) {
        const pid_t child = fork();
        if (child == 0) {
            close(ended[0]);
            /* Keep the writer open until this child exits. */
            *child_index = i;
            return NMO_PLATFORM_FORK_CHILD;
        }
        if (child < 0) {
            failure = errno;
            break;
        }
    }
    close(ended[1]);
    /* EOF waits for just the children in this batch. */
    char byte;
    ssize_t length;
    do {
        length = read(ended[0], &byte, sizeof(byte));
    } while (length > 0 || (length < 0 && errno == EINTR));
    if (failure == 0 && length < 0) failure = errno;
    close(ended[0]);
    if (failure == 0) return NMO_PLATFORM_FORK_PARENT;
    errno = failure;
    return NMO_PLATFORM_FORK_ERROR;
}
#else
nmo_platform_fork_result_t nmo_platform_fork(void)
{
    errno = ENOSYS;
    return NMO_PLATFORM_FORK_UNSUPPORTED;
}

nmo_platform_fork_result_t nmo_platform_fork_batch(size_t count, size_t *child_index)
{
    (void)count;
    (void)child_index;
    return nmo_platform_fork();
}
#endif

char *nmo_platform_executable_path(void)
{
#if defined(__APPLE__)
    uint32_t size = 0;
    (void)_NSGetExecutablePath(NULL, &size); /* tells the size */
    char *path = (char *)malloc(size > 0 ? size : 1);
    if (path != NULL && _NSGetExecutablePath(path, &size) != 0) {
        free(path);
        path = NULL;
    }
    return path;
#elif defined(__linux__)
    for (size_t capacity = 256;; capacity *= 2) {
        char *path = (char *)malloc(capacity);
        if (path == NULL) {
            return NULL;
        }
        ssize_t length = readlink("/proc/self/exe", path, capacity - 1);
        if (length > 0 && (size_t)length < capacity - 1) {
            path[length] = '\0';
            return path;
        }
        free(path);
        if (length <= 0 || capacity >= ((size_t)1 << 20)) {
            return NULL;
        }
    }
#else
    return NULL;
#endif
}

char *nmo_platform_home_directory(void)
{
    const char *home = getenv("HOME");
    return home != NULL && home[0] != '\0' ? platform_copy(home) : NULL;
}

/* ---- Terminals ---- */

bool nmo_platform_is_terminal(FILE *stream)
{
    return stream != NULL && isatty(fileno(stream)) == 1;
}

int nmo_platform_clear_terminal(void)
{
    return system("clear") == 0 ? 0 : -1;
}

void nmo_platform_use_utf8_console(void)
{
}

char *nmo_platform_read_protocol_line(FILE *stream, size_t *size)
{
    char *line = NULL;
    size_t capacity = 0;
    ssize_t read_count = getline(&line, &capacity, stream);
    if (read_count <= 0 || (line[read_count - 1] != '\n' && ferror(stream))) {
        free(line);
        return NULL;
    }
    size_t length = (size_t)read_count;
    if (line[length - 1] == '\n') {
        --length;
    }
    if (length > 0 && line[length - 1] == '\r') {
        --length;
    }
    line[length] = '\0';
    if (size != NULL) {
        *size = length;
    }
    return line;
}

char *nmo_platform_read_line(FILE *stream)
{
    if (stream == NULL) {
        return NULL;
    }
    size_t capacity = 128u;
    size_t length = 0u;
    char *line = (char *)malloc(capacity);
    if (line == NULL) {
        return NULL;
    }
    for (;;) {
        int ch = fgetc(stream);
        if (ch == EOF) {
            if (length == 0u) {
                free(line);
                return NULL;
            }
            break;
        }
        if (ch == '\n') {
            break;
        }
        if (length + 2u > capacity) {
            char *grown = (char *)realloc(line, capacity * 2u);
            if (grown == NULL) {
                free(line);
                return NULL;
            }
            line = grown;
            capacity *= 2u;
        }
        line[length++] = (char)ch;
    }
    if (length > 0u && line[length - 1u] == '\r') {
        length--;
    }
    line[length] = '\0';
    return line;
}

/* ---- Errors ---- */

char *nmo_platform_error_message(void)
{
    return errno != 0 ? platform_copy(strerror(errno)) : NULL;
}

/* ---- Paths ---- */

char nmo_platform_separator(void)
{
    return '/';
}

bool nmo_platform_is_separator(char c)
{
    return c == '/';
}

/* ---- Files read whole ---- */

FILE *nmo_platform_fopen(const char *path, const char *mode)
{
    return fopen(path, mode);
}

int nmo_platform_seek(FILE *file, int64_t offset, int whence)
{
    return fseeko(file, (off_t)offset, whence) == 0 ? 0 : -1;
}

int64_t nmo_platform_tell(FILE *file)
{
    return (int64_t)ftello(file);
}

struct nmo_platform_mapping {
    int fd;
    void *data;
    size_t size;
};

nmo_platform_mapping_t *nmo_platform_map(const char *path, const void **out_data, size_t *out_size)
{
    nmo_platform_mapping_t *mapping = (nmo_platform_mapping_t *)calloc(1, sizeof(*mapping));
    if (mapping == NULL) {
        return NULL;
    }
    mapping->fd = open(path, O_RDONLY);
    struct stat st;
    if (mapping->fd < 0 || fstat(mapping->fd, &st) != 0) {
        if (mapping->fd >= 0) {
            close(mapping->fd);
        }
        free(mapping);
        return NULL;
    }
    mapping->size = (size_t)st.st_size;
    if (mapping->size > 0) {
        mapping->data = mmap(NULL, mapping->size, PROT_READ, MAP_PRIVATE, mapping->fd, 0);
        if (mapping->data == MAP_FAILED) {
            close(mapping->fd);
            free(mapping);
            return NULL;
        }
    }
    *out_data = mapping->data;
    *out_size = mapping->size;
    return mapping;
}

void nmo_platform_unmap(nmo_platform_mapping_t *mapping)
{
    if (mapping == NULL) {
        return;
    }
    if (mapping->data != NULL) {
        munmap(mapping->data, mapping->size);
    }
    close(mapping->fd);
    free(mapping);
}

bool nmo_platform_same_file(const char *a, const char *b)
{
    struct stat sa;
    struct stat sb;
    return stat(a, &sa) == 0 && stat(b, &sb) == 0 && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
}

/* ---- Directories ---- */

/* The slot has one entry, so lookup also handles filesystem normalization and
 * case aliases without conflating distinct hard links in the original folder. */
static char *private_leaf(const char *prefix, size_t prefix_length, const char *name)
{
    if (!*name || strchr(name, '/') || !strcmp(name, ".") || !strcmp(name, "..")) return NULL;
    size_t length = strlen(name);
    if (prefix_length > SIZE_MAX - 2 || length > SIZE_MAX - prefix_length - 2) return NULL;
    char *path = malloc(prefix_length + length + 2);
    if (path) {
        memcpy(path, prefix, prefix_length);
        path[prefix_length] = '/';
        memcpy(path + prefix_length + 1, name, length + 1);
    }
    return path;
}

bool nmo_platform_directory_folds_case(const char *parent) {
#if defined(_PC_CASE_SENSITIVE)
    return pathconf(parent, _PC_CASE_SENSITIVE) == 0;
#elif defined(__linux__)
    int fd = open(parent, O_RDONLY | O_DIRECTORY);
    if (fd < 0) return false;
    bool folded = false;
#ifdef FS_CASEFOLD_FL
    long attributes = 0;
    folded = ioctl(fd, FS_IOC_GETFLAGS, &attributes) == 0 && (attributes & FS_CASEFOLD_FL);
#endif
    struct statfs volume;
    if (!folded && fstatfs(fd, &volume) == 0) {
        folded = volume.f_type == MSDOS_SUPER_MAGIC;
#ifdef EXFAT_SUPER_MAGIC
        folded = folded || volume.f_type == EXFAT_SUPER_MAGIC;
#endif
    }
    close(fd);
    return folded;
#else
    (void)parent;
    return false;
#endif
}

char *nmo_platform_private_leaf_path(const char *slot, const char *name)
{
    return private_leaf(slot, strlen(slot), name);
}

bool nmo_platform_private_leaf_matches(const char *path, const char *name,
                                       const char *candidate, bool fold_case)
{
    const char *slash = strrchr(path, '/');
    if (!slash) return false;
    char *slot = strndup(path, (size_t)(slash - path));
    if (!slot) return false;
    bool native_case = nmo_platform_directory_folds_case(slot);
    free(slot);
    if (fold_case == native_case) {
        char *alias = private_leaf(path, (size_t)(slash - path), candidate);
        bool equal = alias && nmo_platform_same_file(path, alias);
        free(alias);
        return equal;
    }
#ifdef __APPLE__
    /* TMPDIR can be on a differently formatted volume. Compare the logical
     * names using the target's case rule and canonical Unicode equivalence. */
    CFStringRef first = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
    CFStringRef second = CFStringCreateWithCString(NULL, candidate, kCFStringEncodingUTF8);
    CFStringCompareFlags options = kCFCompareNonliteral;
    if (fold_case) options |= kCFCompareCaseInsensitive;
    bool equal = first && second && CFStringCompare(first, second, options) == kCFCompareEqualTo;
    if (first) CFRelease(first);
    if (second) CFRelease(second);
    return equal;
#elif defined(__linux__)
    if (!fold_case) return false;
    /* New casefold entries can live on a different volume than their storage.
     * Use a thread-local UTF-8 locale without changing the process locale. */
    locale_t locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", 0);
    if (!locale) return false;
    locale_t previous = uselocale(locale);
    mbstate_t left = {0}, right = {0};
    bool equal = true;
    while (*name && *candidate) {
        wchar_t a, b;
        size_t n = mbrtowc(&a, name, MB_CUR_MAX, &left);
        size_t m = mbrtowc(&b, candidate, MB_CUR_MAX, &right);
        if (n > MB_CUR_MAX || m > MB_CUR_MAX || towlower(a) != towlower(b)) {
            equal = false;
            break;
        }
        name += n;
        candidate += m;
    }
    equal = equal && !*name && !*candidate;
    uselocale(previous);
    freelocale(locale);
    return equal;
#else
    (void)name;
    return false;
#endif
}

int nmo_platform_make_directory(const char *path)
{
    if (mkdir(path, 0777) == 0) {
        return 0;
    }
    return errno == EEXIST ? 1 : -1;
}

int nmo_platform_remove_directory(const char *path)
{
    return rmdir(path) == 0 ? 0 : -1;
}

bool nmo_platform_is_directory(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int nmo_platform_list_directory(const char *path, bool (*visit)(void *context, const char *name),
                                void *context)
{
    DIR *dir = opendir(path[0] != '\0' ? path : ".");
    if (dir == NULL) {
        return -1;
    }
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL && visit(context, entry->d_name)) {
    }
    closedir(dir);
    return 0;
}

char *nmo_platform_make_temporary_directory(const char *prefix)
{
    const char *base = getenv("TMPDIR");
    if (base == NULL || base[0] == '\0') {
        base = "/tmp";
    }
    static const char unique[] = "XXXXXX";
    size_t base_length = strlen(base);
    size_t prefix_length = strlen(prefix);
    size_t joint = base[base_length - 1] == '/' ? 0 : 1;
    char *path = (char *)malloc(base_length + joint + prefix_length + sizeof(unique));
    if (path == NULL) {
        return NULL;
    }
    memcpy(path, base, base_length);
    if (joint != 0) {
        path[base_length] = '/';
    }
    memcpy(path + base_length + joint, prefix, prefix_length);
    memcpy(path + base_length + joint + prefix_length, unique, sizeof(unique));
    if (mkdtemp(path) == NULL) {
        free(path);
        return NULL;
    }
    return path;
}

/* ---- Files written to replace others at once ---- */

struct nmo_platform_file {
    int fd;
};

static int platform_open_new_fd(const char *path, const char *like, int *out_fd)
{
    *out_fd = -1;
    if (path == NULL) {
        return -1;
    }
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) {
        return errno == EEXIST ? 1 : -1;
    }
    /* Preserve an existing target's permissions when staging a replacement;
       brand-new destinations keep the process umask applied by open(0666). */
    struct stat st;
    if (like != NULL && stat(like, &st) == 0 && S_ISREG(st.st_mode)) {
        (void)fchmod(fd, st.st_mode & 0777);
    }
    *out_fd = fd;
    return 0;
}

int nmo_platform_file_create_new(const char *path, const char *like, nmo_platform_file_t **out_file)
{
    if (out_file == NULL) {
        return -1;
    }
    *out_file = NULL;
    int fd = -1;
    int status = platform_open_new_fd(path, like, &fd);
    if (status != 0) {
        return status;
    }
    nmo_platform_file_t *file = (nmo_platform_file_t *)malloc(sizeof(*file));
    if (file == NULL) {
        close(fd);
        unlink(path);
        return -1;
    }
    file->fd = fd;
    *out_file = file;
    return 0;
}

int nmo_platform_stream_create_new(const char *path, const char *like, bool binary, FILE **out_stream)
{
    if (out_stream == NULL) {
        return -1;
    }
    *out_stream = NULL;
    int fd = -1;
    int status = platform_open_new_fd(path, like, &fd);
    if (status != 0) {
        return status;
    }
    FILE *stream = fdopen(fd, binary ? "wb" : "w");
    if (stream == NULL) {
        close(fd);
        unlink(path);
        return -1;
    }
    *out_stream = stream;
    return 0;
}

int nmo_platform_file_write(nmo_platform_file_t *file, const void *data, size_t size)
{
    size_t written = 0;
    while (written < size) {
        ssize_t n = write(file->fd, (const char *)data + written, size - written);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return -1;
        }
        written += (size_t)n;
    }
    return 0;
}

int nmo_platform_file_sync(nmo_platform_file_t *file, bool data_only)
{
#if defined(__linux__)
    if (data_only) {
        return fdatasync(file->fd) == 0 ? 0 : -1;
    }
#else
    (void)data_only; /* no fdatasync: the whole of it */
#endif
    return fsync(file->fd) == 0 ? 0 : -1;
}

int nmo_platform_file_close(nmo_platform_file_t *file)
{
    int result = close(file->fd) == 0 ? 0 : -1;
    free(file);
    return result;
}

int nmo_platform_replace(const char *from, const char *to, bool write_through)
{
    (void)write_through; /* rename is atomic; its durability is the directory's sync */
    return rename(from, to) == 0 ? 0 : -1;
}

int nmo_platform_sync_directory(const char *path)
{
    int flags = O_RDONLY;
#ifdef O_DIRECTORY
    flags |= O_DIRECTORY;
#endif
    int fd = open(path, flags);
    if (fd < 0) {
        return -1;
    }
    int result;
    do {
        result = fsync(fd);
    } while (result != 0 && errno == EINTR);
    int saved = errno;
    if (close(fd) != 0 && result == 0) {
        return -1;
    }
    errno = saved;
    return result == 0 ? 0 : -1;
}

int nmo_platform_remove(const char *path)
{
    return unlink(path) == 0 ? 0 : -1;
}

/* ---- Shared libraries ---- */

static void platform_dl_error(char **out_error, const char *fallback)
{
    if (out_error != NULL) {
        const char *message = dlerror();
        *out_error = platform_copy(message != NULL ? message : fallback);
    }
}

void *nmo_platform_library_open(const char *path, char **out_error)
{
    dlerror(); /* forget any error before this one */
    void *library = dlopen(path, RTLD_NOW);
    if (library == NULL) {
        platform_dl_error(out_error, "dynamic loader error (unknown)");
    }
    return library;
}

int nmo_platform_library_symbol(void *library, const char *name, void **out_symbol, char **out_error)
{
    dlerror();
    *out_symbol = dlsym(library, name);
    const char *message = dlerror();
    if (message != NULL) {
        *out_symbol = NULL;
        if (out_error != NULL) {
            *out_error = platform_copy(message);
        }
        return -1;
    }
    return 0;
}

void nmo_platform_library_close(void *library)
{
    if (library != NULL) {
        (void)dlclose(library);
    }
}


bool nmo_platform_durable_groups_supported(void) { return true; }
int nmo_platform_path_kind(const char *path)
{
    struct stat st;
    if (lstat(path,&st)!=0) return errno==ENOENT?0:-1;
    return S_ISREG(st.st_mode)?1:S_ISDIR(st.st_mode)?2:S_ISLNK(st.st_mode)?3:4;
}
char *nmo_platform_canonical_path(const char *path)
{
    if(!path||!*path) return NULL;
    char *resolved=realpath(path,NULL);
    if(resolved || errno!=ENOENT) return resolved;
    char *copy=platform_copy(path);if(!copy) return NULL;
    char *slash=strrchr(copy,'/');const char *leaf=slash?slash+1:copy;
    if(!*leaf || !strcmp(leaf,".") || !strcmp(leaf,"..")) {free(copy);return NULL;}
    char *name=platform_copy(leaf);
    if(slash) *slash=0;
    char *dir=realpath(slash?(*copy?copy:"/"):".",NULL);
    char *out=NULL;
    if(dir&&name) {size_t n=strlen(dir)+strlen(name)+2;out=malloc(n);if(out) snprintf(out,n,"%s%s%s",dir,!strcmp(dir,"/")?"":"/",name);}
    free(copy);free(name);free(dir);return out;
}
struct nmo_platform_lock { int fd; };
int nmo_platform_lock_file(const char *path,nmo_platform_lock_t **out)
{
    *out=NULL;
    int flags=O_CREAT|O_RDWR;
#ifdef O_NOFOLLOW
    flags|=O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    flags|=O_CLOEXEC;
#endif
    int fd=open(path,flags,0600);if(fd<0) return -1;
    struct stat st;
    if(fstat(fd,&st)!=0||!S_ISREG(st.st_mode)) {close(fd);return -1;}
    if(flock(fd,LOCK_EX|LOCK_NB)!=0) {int code=errno;close(fd);errno=code;return code==EWOULDBLOCK||code==EAGAIN?1:-1;}
    nmo_platform_lock_t *lock=malloc(sizeof(*lock));
    if(!lock) {close(fd);errno=ENOMEM;return -1;}
    lock->fd=fd;*out=lock;return 0;
}
void nmo_platform_unlock_file(nmo_platform_lock_t *lock)
{
    if(lock) {close(lock->fd);free(lock);}
}
void nmo_platform_ignore_sigpipe(void)
{
    (void)signal(SIGPIPE, SIG_IGN);
}
bool nmo_platform_is_broken_pipe_error(int errnum)
{
    return errnum == EPIPE;
}
