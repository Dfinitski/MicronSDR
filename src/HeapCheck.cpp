// Diagnostics: crash report and heap validation, see HeapCheck.h
#include "HeapCheck.h"
#ifdef _WIN32
#include <windows.h>
#include <atomic>

// ---- a log line without the heap: a fixed buffer, Win32 file calls ----
namespace {
struct Line
{
    char b[512];
    int n;
    Line() : n(0) { b[0] = 0; }
    Line &s(const char *t) { while(t && *t && n < 500) b[n++] = *t++; b[n] = 0; return *this; }
    Line &u(unsigned long long v, int base = 10, int minDigits = 1)
    {
        char t[32];
        int k = 0;
        do { int d = (int)(v % base); t[k++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v /= base; } while(v && k < 30);
        while(k < minDigits && k < 30) t[k++] = '0';
        while(k > 0 && n < 500) b[n++] = t[--k];
        b[n] = 0;
        return *this;
    }
    Line &x(unsigned long long v) { s("0x"); return u(v, 16); }
};

wchar_t g_logPath[MAX_PATH] = { 0 };

void logPathInit()
{
    if(g_logPath[0])
        return;
    wchar_t home[MAX_PATH];
    DWORD k = GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
    if(k == 0 || k >= MAX_PATH - 40)
        return;
    lstrcpyW(g_logPath, home);
    lstrcatW(g_logPath, L"\\MicronSDR\\micron_log.txt");
}

void writeLine(Line &l)
{
    if(!g_logPath[0])
        return;
    l.s("\r\n");
    HANDLE h = CreateFileW(g_logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if(h == INVALID_HANDLE_VALUE)
        return;
    DWORD w;
    WriteFile(h, l.b, (DWORD)l.n, &w, NULL);
    CloseHandle(h);
}

Line &stamp(Line &l)
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    l.u(t.wHour, 10, 2).s(":").u(t.wMinute, 10, 2).s(":").u(t.wSecond, 10, 2).s(".").u(t.wMilliseconds, 10, 3).s(" E ");
    return l;
}

void frameLine(const char *what, unsigned long long addr)
{
    Line l;
    l.s("  ").s(what).s(" ");
    HMODULE mod = 0;
    char name[MAX_PATH];
    if(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCSTR)(ULONG_PTR)addr, &mod) && mod && GetModuleFileNameA(mod, name, MAX_PATH))
    {
        const char *b = name;
        for(const char *p = name; *p; p++)
            if(*p == '\\' || *p == '/')
                b = p + 1;
        l.s(b).s("+").x(addr - (unsigned long long)(ULONG_PTR)mod);
    }
    else
        l.x(addr);
    writeLine(l);
}

std::atomic<int> g_inCrash(0);

LONG WINAPI crashFilter(EXCEPTION_POINTERS *ep)
{
    if(g_inCrash.fetch_add(1) > 0)
        return EXCEPTION_CONTINUE_SEARCH;       // a second crash (e.g. in another thread): only the first
    Line l;
    stamp(l).s("CRASH: exception ").x(ep->ExceptionRecord->ExceptionCode).s(" in thread ").u(GetCurrentThreadId());
    writeLine(l);
    if(ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
    {
        Line a;
        a.s("  ").s(ep->ExceptionRecord->ExceptionInformation[0] ? "write to " : "read from ").x(ep->ExceptionRecord->ExceptionInformation[1]);
        writeLine(a);
    }
#if defined(_M_X64) || defined(__x86_64__)
    CONTEXT ctx = *ep->ContextRecord;
    for(int i = 0; i < 40 && ctx.Rip; i++)
    {
        frameLine(i == 0 ? "at  " : "from", ctx.Rip);
        DWORD64 imageBase = 0;
        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &imageBase, NULL);
        if(!fn)
        {
            ctx.Rip = *(DWORD64 *)ctx.Rsp;      // a leaf function: the return address is on top
            ctx.Rsp += 8;
        }
        else
        {
            PVOID handlerData = 0;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, fn, &ctx, &handlerData, &establisher, NULL);
        }
    }
#else
    frameLine("at  ", (unsigned long long)(ULONG_PTR)ep->ExceptionRecord->ExceptionAddress);
#endif
    // end the process here: a damaged heap must not be used any more (no hang in a heap lock)
    TerminateProcess(GetCurrentProcess(), 3);
    return EXCEPTION_CONTINUE_SEARCH;
}

std::atomic<const char *> g_lastOk(nullptr);
std::atomic<unsigned long long> g_lastOkMs(0);
std::atomic<unsigned long> g_lastOkThread(0);
std::atomic<bool> g_reported(false);
}

void installCrashReporter(const wchar_t *logPath)
{
    if(logPath && lstrlenW(logPath) < MAX_PATH - 1)
        lstrcpyW(g_logPath, logPath);           // the log of main.cpp
    logPathInit();
    SetUnhandledExceptionFilter(crashFilter);
}

// ---- exit diagnostics: every exception from now on (first chance), with its stack ----
namespace {
std::atomic<int> g_vehCount(0);

LONG WINAPI exitVeh(EXCEPTION_POINTERS *ep)
{
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    if(code == 0x406D1388u || code == 0x40010006u || code == 0x4001000Au)
        return EXCEPTION_CONTINUE_SEARCH;       // thread names, OutputDebugString: not errors
    if(g_vehCount.fetch_add(1) >= 6)
        return EXCEPTION_CONTINUE_SEARCH;
    Line l;
    stamp(l).s("EXIT EXCEPTION (first chance) ").x(code).s(" in thread ").u(GetCurrentThreadId());
    writeLine(l);
    if(code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
    {
        Line a;
        a.s("  ").s(ep->ExceptionRecord->ExceptionInformation[0] ? "write to " : "read from ").x(ep->ExceptionRecord->ExceptionInformation[1]);
        writeLine(a);
    }
    if(code == EXCEPTION_STACK_OVERFLOW)
    {
        frameLine("at  ", (unsigned long long)(ULONG_PTR)ep->ExceptionRecord->ExceptionAddress);
        return EXCEPTION_CONTINUE_SEARCH;       // no room for an unwind
    }
#if defined(_M_X64) || defined(__x86_64__)
    CONTEXT ctx = *ep->ContextRecord;
    for(int i = 0; i < 30 && ctx.Rip; i++)
    {
        frameLine(i == 0 ? "at  " : "from", ctx.Rip);
        DWORD64 imageBase = 0;
        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &imageBase, NULL);
        if(!fn)
        {
            ctx.Rip = *(DWORD64 *)ctx.Rsp;
            ctx.Rsp += 8;
        }
        else
        {
            PVOID handlerData = 0;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, fn, &ctx, &handlerData, &establisher, NULL);
        }
    }
#else
    frameLine("at  ", (unsigned long long)(ULONG_PTR)ep->ExceptionRecord->ExceptionAddress);
#endif
    return EXCEPTION_CONTINUE_SEARCH;
}

void exitMark(const char *what)
{
    Line l;
    stamp(l).s(what);
    writeLine(l);
}
}

void armExitDiagnostics()
{
    logPathInit();
    SetUnhandledExceptionFilter(crashFilter);   // again: a library may have replaced it
    AddVectoredExceptionHandler(1, exitVeh);
    exitMark("exit diagnostics armed");
}

void heapCheckAt(const char *where, int minIntervalMs, long long *last)
{
    // only when asked for (environment MICRONSDR_HEAPCHECK=1): with the full page heap of Windows
    // (PageHeap_on.reg) a damage is caught at the faulting instruction itself, these checks only
    // slow it down
    static int enabled = -1;
    if(enabled < 0)
    {
        char v[8];
        enabled = (GetEnvironmentVariableA("MICRONSDR_HEAPCHECK", v, sizeof(v)) > 0 && v[0] == '1') ? 1 : 0;
    }
    if(!enabled || g_reported.load())
        return;
    unsigned long long now = (unsigned long long)GetTickCount();
    if(minIntervalMs > 0 && (long long)(now - *last) < minIntervalMs)
        return;
    *last = (long long)now;
    HANDLE heaps[64];
    DWORD n = GetProcessHeaps(64, heaps);
    if(n > 64)
        n = 64;
    for(DWORD i = 0; i < n; i++)
    {
        if(!HeapValidate(heaps[i], 0, NULL))
        {
            if(g_reported.exchange(true))
                return;
            Line l;
            const char *ok = g_lastOk.load();
            stamp(l).s("HEAP CORRUPT found at ").s(where).s(" (thread ").u(GetCurrentThreadId())
                .s("); last intact check: ").s(ok ? ok : "-").s(" (thread ").u(g_lastOkThread.load())
                .s(", ").u(now - g_lastOkMs.load()).s(" ms before)");
            writeLine(l);
            RaiseException(0xE0000ABCu, EXCEPTION_NONCONTINUABLE, 0, NULL);     // stack of this thread
            return;
        }
    }
    g_lastOk.store(where);
    g_lastOkMs.store(now);
    g_lastOkThread.store(GetCurrentThreadId());
}
#else
void armExitDiagnostics() {}
void installCrashReporter(const wchar_t *) {}
void heapCheckAt(const char *, int, long long *) {}
#endif
