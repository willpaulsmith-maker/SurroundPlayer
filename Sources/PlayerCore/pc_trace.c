// Engine breadcrumbs (see pc_trace.h).
#include "pc_trace.h"
#include "pc_platform.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

static pc_mutex lock;
static FILE *out;
static int state;            // 0 not looked yet, 1 on, -1 off
static int64_t t0;

#ifdef _WIN32
static volatile LONG faults;

// "module+0xoffset" for an address
static void where(DWORD64 a, char *buf, size_t n) {
    HMODULE m = NULL;
    char path[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)(uintptr_t)a, &m) && m)
        GetModuleFileNameA(m, path, sizeof(path));
    const char *base = strrchr(path, '\\');
    base = base ? base + 1 : path;
    snprintf(buf, n, "%s+0x%llx", base, m ? (unsigned long long)(a - (DWORD64)(uintptr_t)m) : (unsigned long long)a);
}

// First-chance faults: the CLR turns some (a null reference in C#) into exceptions it handles, so these are
// logged and passed on, never swallowed. Only the first 20 are written.
static LONG CALLBACK on_fault(EXCEPTION_POINTERS *ep) {
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_STACK_OVERFLOW && code != EXCEPTION_ILLEGAL_INSTRUCTION &&
        code != EXCEPTION_INT_DIVIDE_BY_ZERO && code != EXCEPTION_IN_PAGE_ERROR && code != 0xC0000374u /* heap corruption */ &&
        code != EXCEPTION_ARRAY_BOUNDS_EXCEEDED && code != EXCEPTION_DATATYPE_MISALIGNMENT)
        return EXCEPTION_CONTINUE_SEARCH;
    if (InterlockedIncrement(&faults) > 20) return EXCEPTION_CONTINUE_SEARCH;
    char w[MAX_PATH + 32];
    where((DWORD64)(uintptr_t)ep->ExceptionRecord->ExceptionAddress, w, sizeof(w));
    unsigned long long info = ep->ExceptionRecord->NumberParameters >= 2 ? ep->ExceptionRecord->ExceptionInformation[1] : 0;
    pc_trace("FAULT 0x%08lx at %s (%s 0x%llx)", (unsigned long)code, w,
             ep->ExceptionRecord->NumberParameters >= 1 && ep->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading", info);
#if defined(_M_X64) || defined(__x86_64__)
    if (code != EXCEPTION_STACK_OVERFLOW) {
        CONTEXT c = *ep->ContextRecord;
        for (int i = 0; i < 32 && c.Rip; i++) {
            where(c.Rip, w, sizeof(w));
            pc_trace("  #%d %s", i, w);
            DWORD64 img = 0;
            PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &img, NULL);
            if (!f) {                              // a leaf function: the return address is on top of the stack
                if (IsBadReadPtr((void *)(uintptr_t)c.Rsp, 8)) break;
                c.Rip = *(DWORD64 *)(uintptr_t)c.Rsp;
                c.Rsp += 8;
            } else {
                void *hd = NULL;
                DWORD64 est = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, img, c.Rip, f, &c, &hd, &est, NULL);
            }
        }
    }
#endif
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

static int start(void) {
    char path[1024] = "";
#ifdef _WIN32
    // the process's own environment (a variable the app set after the C runtime started is seen too)
    DWORD n = GetEnvironmentVariableA("SURROUND_ENGINE_TRACE", path, sizeof(path));
    if (n == 0 || n >= sizeof(path)) path[0] = 0;
#else
    const char *e = getenv("SURROUND_ENGINE_TRACE");
    if (e) snprintf(path, sizeof(path), "%s", e);
#endif
    if (!path[0] || !(out = fopen(path, "a"))) return -1;
    t0 = pc_now_ns();
#ifdef _WIN32
    AddVectoredExceptionHandler(1, on_fault);
#endif
    return 1;
}

void pc_trace(const char *fmt, ...) {
    static int init;
    if (!init) { pc_mutex_init(&lock); init = 1; }   // first call comes from pc_player_create, on one thread
    if (state < 0) return;
    pc_mutex_lock(&lock);
    if (!state) state = start();
    if (state > 0) {
#ifdef _WIN32
        unsigned long tid = GetCurrentThreadId();
#else
        unsigned long tid = 0;
#endif
        fprintf(out, "[%8lld ms t%lu] ", (long long)((pc_now_ns() - t0) / 1000000), tid);
        va_list ap;
        va_start(ap, fmt);
        vfprintf(out, fmt, ap);
        va_end(ap);
        fputc('\n', out);
        fflush(out);
    }
    pc_mutex_unlock(&lock);
}
