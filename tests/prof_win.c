/* The benchmark's sampling profiler on Windows (see prof.h).
 *
 * A thread of its own wakes about once a millisecond, and for each other
 * thread of the process: suspends it, reads where it is, walks its stack
 * with the unwind data every x64 function but a leaf has
 * (RtlLookupFunctionEntry, RtlVirtualUnwind), and lets it go on. Nothing
 * is allocated while a thread is held, so a thread held inside the heap
 * cannot hold the profiler up. Each sample counts once for every function
 * on that stack (inclusive) and once for the function it is in (self).
 * Names come from DbgHelp: the program's own from its .pdb (build it
 * RelWithDebInfo), Windows' own from their exports. A thread waiting for
 * work (in NtWaitFor..., NtRemoveIoCompletion, NtDelayExecution) is counted
 * too: its share says how long it waited. */
#include "prof.h"

#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FRAMES 48
#define MAX_THREADS 64
#define TABLE (1u << 16)

typedef struct {
    DWORD64 key;  /* the function's start, or the address when it has no unwind data */
    long incl, self;
} entry;

static entry *table;
static long samples;
static volatile LONG running;
static volatile LONG busy; /* the sampler holds the table */
static HANDLE threads[MAX_THREADS];
static DWORD thread_ids[MAX_THREADS];
static int nthreads;
static DWORD self_id;

static entry *slot(DWORD64 key)
{
    size_t h = (size_t)((key * 11400714819323198485ull) >> 48) & (TABLE - 1);
    for (size_t probe = 0; probe < TABLE; probe++) {
        entry *e = &table[h];
        if (e->key == key || e->key == 0) {
            e->key = key;
            return e;
        }
        h = (h + 1) & (TABLE - 1);
    }
    return NULL;
}

/* The process's threads but this one, opened once each. */
static void find_threads(void)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te;
    te.dwSize = sizeof(te);
    DWORD pid = GetCurrentProcessId();
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == self_id) continue;
        int known = 0;
        for (int i = 0; i < nthreads; i++) known |= thread_ids[i] == te.th32ThreadID;
        if (known || nthreads == MAX_THREADS) continue;
        HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
        if (!h) continue;
        threads[nthreads] = h;
        thread_ids[nthreads++] = te.th32ThreadID;
    }
    CloseHandle(snap);
}

/* Threads that ended: closed and dropped. */
static void drop_ended(void)
{
    for (int i = 0; i < nthreads;) {
        DWORD code = 0;
        if (GetExitCodeThread(threads[i], &code) && code != STILL_ACTIVE) {
            CloseHandle(threads[i]);
            threads[i] = threads[nthreads - 1];
            thread_ids[i] = thread_ids[nthreads - 1];
            nthreads--;
        } else {
            i++;
        }
    }
}

static int sample_thread(HANDLE h, DWORD64 *keys)
{
    if (SuspendThread(h) == (DWORD)-1) return 0;
    CONTEXT ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.ContextFlags = CONTEXT_FULL;
    int n = 0;
#ifdef _MSC_VER
    __try {
#endif
    if (GetThreadContext(h, &ctx)) {
        while (n < MAX_FRAMES && ctx.Rip) {
            DWORD64 base = 0;
            PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(ctx.Rip, &base, NULL);
            keys[n++] = f ? base + f->BeginAddress : ctx.Rip;
            if (!f) {
                /* A leaf: its return address is where the stack points. */
                if (!ctx.Rsp) break;
                ctx.Rip = *(DWORD64 *)ctx.Rsp;
                ctx.Rsp += 8;
            } else {
                PVOID handler_data = NULL;
                DWORD64 frame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx.Rip, f, &ctx, &handler_data, &frame, NULL);
            }
        }
    }
#ifdef _MSC_VER
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        /* A stack that could not be walked to the end: what was read counts. */
    }
#endif
    ResumeThread(h);
    return n;
}

static DWORD WINAPI sampler(LPVOID unused)
{
    (void)unused;
    timeBeginPeriod(1);
    DWORD64 keys[MAX_FRAMES];
    int tick = 0;
    while (running) {
        Sleep(1);
        if (tick++ % 50 == 0) {
            drop_ended();
            find_threads();
        }
        InterlockedExchange(&busy, 1);
        for (int t = 0; t < nthreads; t++) {
            int n = sample_thread(threads[t], keys);
            if (!n) continue;
            samples++;
            entry *top = slot(keys[0]);
            if (top) top->self++;
            for (int i = 0; i < n; i++) {
                int seen = 0;
                for (int j = 0; j < i && !seen; j++) seen = keys[j] == keys[i];
                if (seen) continue;
                entry *e = slot(keys[i]);
                if (e) e->incl++;
            }
        }
        InterlockedExchange(&busy, 0);
    }
    timeEndPeriod(1);
    return 0;
}

void prof_start(void)
{
    if (!getenv("BRODALF_PROFILE") || table) return;
    table = calloc(TABLE, sizeof(entry));
    if (!table) return;
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(GetCurrentProcess(), NULL, TRUE);
    running = 1;
    DWORD id = 0;
    HANDLE h = CreateThread(NULL, 0, sampler, NULL, CREATE_SUSPENDED, &id);
    if (!h) { running = 0; return; }
    self_id = id;
    SetThreadPriority(h, THREAD_PRIORITY_TIME_CRITICAL);
    ResumeThread(h);
    CloseHandle(h);
}

static int by_incl(const void *a, const void *b)
{
    const entry *x = a, *y = b;
    return (y->incl > x->incl) - (y->incl < x->incl);
}

void prof_phase(const char *what)
{
    if (!table) return;
    /* Hold the sampler off while the table is read and cleared. */
    while (InterlockedCompareExchange(&busy, 2, 0) != 0) Sleep(0);
    long total = samples;
    entry *copy = NULL;
    size_t n = 0;
    if (total > 0) {
        copy = malloc(sizeof(entry) * TABLE);
        if (copy)
            for (size_t i = 0; i < TABLE; i++)
                if (table[i].key) copy[n++] = table[i];
    }
    memset(table, 0, sizeof(entry) * TABLE);
    samples = 0;
    InterlockedExchange(&busy, 0);
    if (!copy) return;
    qsort(copy, n, sizeof(entry), by_incl);
    printf("  profile of \"%s\": %ld samples over all threads (incl%% / self%%)\n", what, total);
    char buf[sizeof(SYMBOL_INFO) + 256];
    for (size_t i = 0; i < n && i < 40; i++) {
        SYMBOL_INFO *si = (SYMBOL_INFO *)buf;
        memset(buf, 0, sizeof(buf));
        si->SizeOfStruct = sizeof(SYMBOL_INFO);
        si->MaxNameLen = 255;
        DWORD64 disp = 0;
        const char *name = SymFromAddr(GetCurrentProcess(), copy[i].key, &disp, si) ? si->Name : NULL;
        char mod[64] = "?";
        IMAGEHLP_MODULE64 m;
        memset(&m, 0, sizeof(m));
        m.SizeOfStruct = sizeof(m);
        if (SymGetModuleInfo64(GetCurrentProcess(), copy[i].key, &m)) snprintf(mod, sizeof(mod), "%s", m.ModuleName);
        printf("  %5.1f%% %5.1f%%  %s!%s%s\n", 100.0 * copy[i].incl / total, 100.0 * copy[i].self / total, mod,
               name ? name : "?", name && disp ? "+?" : "");
    }
    fflush(stdout);
    free(copy);
}
