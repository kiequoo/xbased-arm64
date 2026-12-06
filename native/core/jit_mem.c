/*
 * xbased native core — memory for generated code (jit_mem.h).
 */
#include "native/core/jit_mem.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#define JIT_PAGE 4096u

#ifdef XBASED_UWP
/* the app container's own (api-ms-win-core-memory-l1-1-3): the plain
 * VirtualAlloc can't make executable pages there */
WINBASEAPI PVOID WINAPI VirtualAllocFromApp(PVOID BaseAddress, SIZE_T Size, ULONG AllocationType, ULONG Protection);
WINBASEAPI BOOL WINAPI VirtualProtectFromApp(PVOID Address, SIZE_T Size, ULONG NewProtection, PULONG OldProtection);
#endif

bool nc_jit_wx(void)
{
#ifdef XBASED_UWP
    return true;
#else
    return false;
#endif
}

void *nc_jit_alloc(size_t size)
{
#if defined(XBASED_UWP)
    return VirtualAllocFromApp(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#elif defined(_WIN32)
    return VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
#else
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? NULL : p;
#endif
}

void nc_jit_release(void *p, size_t size)
{
    if (!p) {
        return;
    }
#ifdef _WIN32
    (void)size;
    VirtualFree(p, 0, MEM_RELEASE);
#else
    munmap(p, size);
#endif
}

bool nc_jit_manage(NcJit *j, void *p, size_t size)
{
    memset(j, 0, sizeof(*j));
    j->base = (uint8_t *)p;
    j->size = size;
    if (!nc_jit_wx()) {
        return true;
    }
    if (((uintptr_t)p & (JIT_PAGE - 1)) || (size & (JIT_PAGE - 1))) {
        return false;
    }
    j->exec = (uint8_t *)calloc(size / JIT_PAGE, 1);
    return j->exec != NULL;
}

void nc_jit_forget(NcJit *j)
{
    free(j->exec);
    memset(j, 0, sizeof(*j));
}

void nc_jit_writable(NcJit *j, const void *p, size_t len)
{
    if (!j->exec || !len) {
        return;
    }
    const uint8_t *b = (const uint8_t *)p;
    if (b < j->base || b >= j->base + j->size) {
        return;
    }
    size_t first = (size_t)(b - j->base) / JIT_PAGE;
    size_t last = ((size_t)(b - j->base) + len - 1) / JIT_PAGE;
    if (last >= j->size / JIT_PAGE) {
        last = j->size / JIT_PAGE - 1;
    }
#ifdef XBASED_UWP
    /* the executable pages among them writable again, a run at a time */
    for (size_t i = first; i <= last;) {
        if (!j->exec[i]) {
            i++;
            continue;
        }
        size_t k = i;
        while (k <= last && j->exec[k]) {
            k++;
        }
        ULONG old;
        VirtualProtectFromApp(j->base + i * JIT_PAGE, (k - i) * JIT_PAGE, PAGE_READWRITE, &old);
        memset(j->exec + i, 0, k - i);
        i = k;
    }
#endif
    if (j->lo == j->hi) {
        j->lo = first;
        j->hi = last + 1;
    } else {
        j->lo = first < j->lo ? first : j->lo;
        j->hi = last + 1 > j->hi ? last + 1 : j->hi;
    }
}

void nc_jit_executable(NcJit *j)
{
    if (!j->exec || j->lo == j->hi) {
        return;
    }
#ifdef XBASED_UWP
    ULONG old;
    /* (x86's instruction cache follows the stores: no flush) */
    VirtualProtectFromApp(j->base + j->lo * JIT_PAGE, (j->hi - j->lo) * JIT_PAGE, PAGE_EXECUTE_READ, &old);
#endif
    memset(j->exec + j->lo, 1, j->hi - j->lo);
    j->lo = j->hi = 0;
}
