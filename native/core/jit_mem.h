/*
 * xbased native core — memory for generated code (the guest CPU's
 * translator cpu/cpu_x86.cpp, the faulting-instruction runner cpu/x64emu.cpp,
 * the DSP's recompiler dev/apu/dsp/dsp_rec.cpp).
 *
 * Where the host lets a page be writable and executable at once (Windows on
 * a PC, Linux) the memory is that, and nc_jit_writable / nc_jit_executable
 * do nothing. An Xbox app (UWP, the codeGeneration capability) may never
 * have both (W^X: VirtualProtectFromApp refuses PAGE_EXECUTE_READWRITE): the
 * code's pages are made writable before code is written there and
 * executable again before it runs, the pages written since kept as one
 * range and turned back in one call.
 */
#ifndef NC_JIT_MEM_H
#define NC_JIT_MEM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NcJit {
    uint8_t *base;          /* the code's range */
    size_t size;
    size_t lo, hi;          /* made writable since last executable: [lo, hi) pages from base, lo == hi none */
    uint8_t *exec;          /* (W^X) a page's state: 1 executable, 0 writable */
} NcJit;

/* size bytes for code (and data beside it, which stays as it is made):
 * writable and executable where the host allows, else writable alone */
void *nc_jit_alloc(size_t size);
void nc_jit_release(void *p, size_t size);
/* [p, p + size) is code that j manages: as it is now, writable */
bool nc_jit_manage(NcJit *j, void *p, size_t size);
void nc_jit_forget(NcJit *j);
/* [p, p + len) to be written now (W^X: its pages writable till the next
 * nc_jit_executable) */
void nc_jit_writable(NcJit *j, const void *p, size_t len);
/* what was written runs from now on (W^X: those pages executable) */
void nc_jit_executable(NcJit *j);
/* true: the host keeps pages writable and executable apart (the Xbox) */
bool nc_jit_wx(void);

#ifdef __cplusplus
}
#endif

#endif
