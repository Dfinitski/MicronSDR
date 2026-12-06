// Diagnostics (Windows):
//  - crash report: an unhandled exception in any thread writes the code, the thread and the call
//    stack (module + offset per frame) into the log; written without the heap (it may be damaged)
//  - heap validation at check points: when a check finds the heap damaged, the log gets the
//    place and the last place that found it intact (the corruption happened between them), then
//    the crash report of the detecting thread
#ifndef HEAPCHECK_H
#define HEAPCHECK_H

// logPath: the log file (v323: My Documents\\Micronsdr_log\\micron_log.txt, from main.cpp)
void installCrashReporter(const wchar_t *logPath = nullptr);
// from the start of the exit on: every exception (also handled ones) is logged with its stack
void armExitDiagnostics();
void heapCheckAt(const char *where, int minIntervalMs, long long *last);

// at most once per minIntervalMs at this place (0 = every call)
#define HEAP_CHECK(where, ms) do { static long long hcLast_ = 0; heapCheckAt(where, ms, &hcLast_); } while(0)

#endif
