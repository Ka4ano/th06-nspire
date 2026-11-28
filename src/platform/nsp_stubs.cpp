/* Glue symbols that newlib/libstdc++ expect but the Ndless runtime does not
 * provide. All of them are either no-ops or unconditional failures. */

#include <errno.h>
#include <cstdlib>
#include <cstddef>
#include <new>

extern "C" void _init(void)
{
}

extern "C" void _fini(void)
{
}

/* std::filesystem pulls this in on some code paths. */
extern "C" int truncate(const char *path, long long length)
{
    (void)path;
    (void)length;
    errno = ENOSYS;
    return -1;
}

/* newlib's locale helpers are referenced by a few library objects. */
extern "C" const char *__locale_ctype_ptr(void)
{
    return "";
}

/* Heap accounting so the device log can show where the RAM goes. */
unsigned g_NewBytes = 0;

void *operator new(std::size_t size)
{
    void *p = std::malloc(size + 16);
    if (p == NULL)
    {
        extern void nsp_log(const char *fmt, ...);
        nsp_log("[heap] operator new failed for %u bytes (used %u KiB)\n", (unsigned)size,
                (unsigned)(g_NewBytes / 1024));
    }
    if (p != NULL) { *(std::size_t *)p = size; g_NewBytes += (unsigned)size; }
    return p != NULL ? (void *)((char *)p + 16) : NULL;
}

void *operator new[](std::size_t size) { return operator new(size); }
void *operator new(std::size_t size, const std::nothrow_t &) noexcept { return operator new(size); }
void *operator new[](std::size_t size, const std::nothrow_t &) noexcept { return operator new(size); }

void operator delete(void *ptr) noexcept
{
    if (ptr == NULL) { return; }
    char *base = (char *)ptr - 16;
    g_NewBytes -= (unsigned)(*(std::size_t *)base);
    std::free(base);
}

void operator delete[](void *ptr) noexcept { operator delete(ptr); }
void operator delete(void *ptr, std::size_t) noexcept { operator delete(ptr); }
void operator delete[](void *ptr, std::size_t) noexcept { operator delete(ptr); }
