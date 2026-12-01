#include "watch.h"

#include "ini.h"
#include "log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <tlhelp32.h>

#define WATCH_HITS 96
#define WATCH_CALLERS 3
#define CODE_LO 0x00401000u /* the exe's .text (fixed image base) */
#define CODE_HI 0x005B7000u

typedef struct WatchHit {
    uint32_t eip;
    uint32_t callers[WATCH_CALLERS];
    uint32_t args[2]; /* exec slots: the first two stack arguments */
    int slot; /* 0/1 write watch (DR0/DR1), 2/3 execute (DR2/DR3) */
    volatile LONG count;
} WatchHit;

static uint32_t g_address[4];
static WatchHit g_hits[WATCH_HITS];
static volatile LONG g_hit_count;
static volatile LONG g_dropped;
static PVOID g_handler;
static HANDLE g_thread;
static volatile LONG g_stop;
static DWORD g_main_tid;
static int g_armed;
static int g_watch_file;     /* [debug] watch_file */
static int g_armed_by_file;
static char g_watch_path[MAX_PATH];

/* Runs on the game's main thread after a watched write (a trap: EIP is the
 * next instruction) or before a watched function's first instruction (a
 * fault: EIP is the function, [ESP] the return address, then the arguments).
 * Only touches the preallocated table. */
static LONG CALLBACK on_exception(EXCEPTION_POINTERS *info)
{
    CONTEXT *context = info->ContextRecord;
    DWORD dr6;
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    dr6 = context->Dr6;
    if ((dr6 & 0xFu) == 0) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    {
        int slot = (dr6 & 0x1u) ? 0 : (dr6 & 0x2u) ? 1 : (dr6 & 0x4u) ? 2 : 3;
        uint32_t eip = (uint32_t)context->Eip;
        uint32_t callers[WATCH_CALLERS] = {0, 0, 0};
        uint32_t args[2] = {0, 0};
        int found = 0;
        const uint32_t *stack = (const uint32_t *)(uintptr_t)context->Esp;
        if (slot >= 2) {
            args[0] = stack[1];
            args[1] = stack[2];
            context->EFlags |= 0x10000u; /* RF: run the instruction without re-faulting */
        }
        for (int i = 0; i < 48 && found < WATCH_CALLERS; ++i) {
            uint32_t word = stack[i];
            if (word >= CODE_LO && word < CODE_HI) {
                callers[found++] = word;
            }
        }
        {
            LONG n = g_hit_count;
            int done = 0;
            for (LONG i = 0; i < n; ++i) {
                WatchHit *hit = &g_hits[i];
                if (hit->eip == eip && hit->slot == slot &&
                    memcmp(hit->callers, callers, sizeof(callers)) == 0 &&
                    memcmp(hit->args, args, sizeof(args)) == 0) {
                    InterlockedIncrement(&hit->count);
                    done = 1;
                    break;
                }
            }
            if (!done) {
                if (n < WATCH_HITS) {
                    WatchHit *hit = &g_hits[n];
                    hit->eip = eip;
                    memcpy(hit->callers, callers, sizeof(callers));
                    memcpy(hit->args, args, sizeof(args));
                    hit->slot = slot;
                    hit->count = 1;
                    InterlockedIncrement(&g_hit_count);
                } else {
                    InterlockedIncrement(&g_dropped);
                }
            }
        }
    }
    context->Dr6 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}

/* The game's main thread: the oldest thread of this process. */
static DWORD find_main_thread(void)
{
    DWORD pid = GetCurrentProcessId();
    DWORD best = 0;
    ULONGLONG best_time = ~0ULL;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 entry;
    if (snap == INVALID_HANDLE_VALUE) {
        return 0;
    }
    entry.dwSize = sizeof(entry);
    if (Thread32First(snap, &entry)) {
        do {
            if (entry.th32OwnerProcessID == pid) {
                HANDLE thread = OpenThread(THREAD_QUERY_INFORMATION, FALSE, entry.th32ThreadID);
                if (thread != NULL) {
                    FILETIME created, exited, kernel, user;
                    if (GetThreadTimes(thread, &created, &exited, &kernel, &user)) {
                        ULONGLONG t = ((ULONGLONG)created.dwHighDateTime << 32) | created.dwLowDateTime;
                        if (t < best_time) {
                            best_time = t;
                            best = entry.th32ThreadID;
                        }
                    }
                    CloseHandle(thread);
                }
            }
            entry.dwSize = sizeof(entry);
        } while (Thread32Next(snap, &entry));
    }
    CloseHandle(snap);
    return best;
}

static DWORD wanted_dr7(int arm)
{
    DWORD dr7 = 0;
    if (!arm) {
        return 0;
    }
    if (g_address[0] != 0) {
        dr7 |= 0x1u | (0x1u << 16) | (0x3u << 18); /* L0, write, 4 bytes */
    }
    if (g_address[1] != 0) {
        dr7 |= 0x4u | (0x1u << 20) | (0x3u << 22); /* L1, write, 4 bytes */
    }
    if (g_address[2] != 0) {
        dr7 |= 0x10u; /* L2, execute (RW2 = 00, LEN2 = 00) */
    }
    if (g_address[3] != 0) {
        dr7 |= 0x40u; /* L3, execute */
    }
    return dr7;
}

/* Reads the main thread's DR7 (our bits only); returns 0xFFFFFFFF on failure. */
static DWORD read_dr7(HANDLE thread)
{
    CONTEXT check;
    DWORD dr7 = 0xFFFFFFFFu;
    if (SuspendThread(thread) == (DWORD)-1) {
        return dr7;
    }
    memset(&check, 0, sizeof(check));
    check.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (GetThreadContext(thread, &check)) {
        dr7 = check.Dr7 & 0xFFFF00FFu;
    }
    ResumeThread(thread);
    return dr7;
}

/* Under WoW64 a context set on a thread that is inside a system call can be
 * lost when the call returns (seen in 0.9.12: armed, no hits). So set, let the
 * thread run, read DR7 back and retry until it sticks. */
static int set_breakpoints(int arm)
{
    HANDLE thread = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME,
                               FALSE, g_main_tid);
    DWORD want = wanted_dr7(arm);
    int attempt;
    int ok = 0;
    if (thread == NULL) {
        log_warn("watch: cannot open the main thread %lu (%lu)", g_main_tid, GetLastError());
        return 0;
    }
    for (attempt = 1; attempt <= 20 && !ok; ++attempt) {
        CONTEXT context;
        if (SuspendThread(thread) == (DWORD)-1) {
            break;
        }
        memset(&context, 0, sizeof(context));
        context.ContextFlags = CONTEXT_DEBUG_REGISTERS;
        if (GetThreadContext(thread, &context)) {
            context.Dr0 = arm ? g_address[0] : 0;
            context.Dr1 = arm ? g_address[1] : 0;
            context.Dr2 = arm ? g_address[2] : 0;
            context.Dr3 = arm ? g_address[3] : 0;
            context.Dr7 = (context.Dr7 & ~0xFFFF00FFu) | want;
            context.Dr6 = 0;
            SetThreadContext(thread, &context);
        }
        ResumeThread(thread);
        Sleep(5);
        ok = read_dr7(thread) == want;
    }
    CloseHandle(thread);
    if (ok) {
        if (attempt > 2) {
            log_line(0, "watch: debug registers took %d attempts", attempt - 1);
        }
    } else {
        log_warn("watch: the debug registers did not stick (DR7 wanted %08lX)", want);
    }
    return ok;
}

/* While armed: put the registers back if something cleared them. */
static void check_breakpoints(void)
{
    HANDLE thread = OpenThread(THREAD_GET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, g_main_tid);
    DWORD have;
    if (thread == NULL) {
        return;
    }
    have = read_dr7(thread);
    CloseHandle(thread);
    if (have != 0xFFFFFFFFu && have != wanted_dr7(1)) {
        log_warn("watch: DR7 was %08lX, re-arming", have);
        set_breakpoints(1);
    }
}

static void log_hits(void)
{
    LONG n = g_hit_count;
    for (LONG i = 0; i < n; ++i) {
        const WatchHit *hit = &g_hits[i];
        if (hit->slot >= 2) {
            log_line(0, "watch: call %08X from %08X %08X %08X args %08X %08X: %ld times",
                     hit->eip, hit->callers[0], hit->callers[1], hit->callers[2], hit->args[0],
                     hit->args[1], hit->count);
        } else {
            log_line(0, "watch: %08X written at %08X (callers %08X %08X %08X): %ld times",
                     g_address[hit->slot], hit->eip, hit->callers[0], hit->callers[1],
                     hit->callers[2], hit->count);
        }
    }
    if (g_dropped != 0) {
        log_line(0, "watch: %ld hits with new call paths not listed (table full)", g_dropped);
    }
}

/* [debug] watch_file: 1 while the file exists and holds an address. */
static int read_watch_file(uint32_t *a1, uint32_t *a2)
{
    char text[128];
    size_t n;
    char *end = NULL;
    FILE *file = fopen(g_watch_path, "rb");
    if (file == NULL) {
        return 0;
    }
    n = fread(text, 1, sizeof(text) - 1, file);
    fclose(file);
    text[n] = 0;
    *a1 = (uint32_t)strtoul(text, &end, 16);
    *a2 = end != NULL ? (uint32_t)strtoul(end, NULL, 16) : 0;
    return *a1 != 0;
}

static void poll_watch_file(void)
{
    uint32_t a1 = 0, a2 = 0;
    int present = read_watch_file(&a1, &a2);
    if (present && !g_armed) {
        if (g_main_tid == 0) {
            g_main_tid = find_main_thread();
        }
        g_address[0] = a1 & ~0x3u;
        g_address[1] = a2 & ~0x3u;
        InterlockedExchange(&g_hit_count, 0);
        InterlockedExchange(&g_dropped, 0);
        if (g_main_tid != 0 && set_breakpoints(1)) {
            g_armed = 1;
            g_armed_by_file = 1;
            log_line(0, "watch: armed (file) on %08X %08X, main thread %lu", g_address[0],
                     g_address[1], g_main_tid);
        }
    } else if (!present && g_armed && g_armed_by_file) {
        if (set_breakpoints(0)) {
            g_armed = 0;
            g_armed_by_file = 0;
            log_line(0, "watch: disarmed (file removed) on %08X %08X", g_address[0], g_address[1]);
            log_hits();
        }
    }
}

static DWORD WINAPI watch_thread(LPVOID parameter)
{
    int was_down = 0;
    DWORD last_log = GetTickCount();
    DWORD last_poll = GetTickCount();
    (void)parameter;
    while (!g_stop) {
        if (g_watch_file && GetTickCount() - last_poll >= 50u) {
            last_poll = GetTickCount();
            poll_watch_file();
        }
        int down = sh4_hotkey_down(SH4_KEY_WATCH);
        if (down && !was_down) {
            DWORD pid = 0;
            HWND window = GetForegroundWindow();
            if (window != NULL) {
                GetWindowThreadProcessId(window, &pid);
            }
            if (pid == GetCurrentProcessId()) {
                if (g_main_tid == 0) {
                    g_main_tid = find_main_thread();
                }
                if (g_main_tid != 0 && set_breakpoints(!g_armed)) {
                    g_armed = !g_armed;
                    log_line(0, "watch: %s (F6) on %08X %08X, calls %08X %08X, main thread %lu",
                             g_armed ? "armed" : "disarmed", g_address[0], g_address[1],
                             g_address[2], g_address[3], g_main_tid);
                    if (!g_armed) {
                        log_hits();
                    }
                }
            }
        }
        was_down = down;
        if (g_armed && GetTickCount() - last_log >= 5000u) {
            last_log = GetTickCount();
            log_hits();
            check_breakpoints();
        }
        Sleep(20);
    }
    return 0;
}

void watch_start(uint32_t address1, uint32_t address2, uint32_t exec1, uint32_t exec2,
                 int watch_file)
{
    if (address1 == 0 && address2 == 0 && exec1 == 0 && exec2 == 0 && !watch_file) {
        return;
    }
    g_watch_file = watch_file;
    if (watch_file) {
        char *slash;
        GetModuleFileNameA(NULL, g_watch_path, MAX_PATH);
        slash = strrchr(g_watch_path, 0x5C); /* backslash */
        if (slash != NULL && (size_t)(slash - g_watch_path) + 22 < MAX_PATH) {
            memcpy(slash + 1, "sh4_60fps_watch.txt", sizeof("sh4_60fps_watch.txt"));
            log_line(0, "watch: [debug] watch_file arms the write watch while %s exists", g_watch_path);
        } else {
            g_watch_file = 0;
        }
    }
    g_address[0] = address1 & ~0x3u;
    g_address[1] = address2 & ~0x3u;
    g_address[2] = exec1;
    g_address[3] = exec2;
    g_handler = AddVectoredExceptionHandler(1, on_exception);
    if (g_handler == NULL) {
        log_warn("watch: AddVectoredExceptionHandler failed; F6 is not available");
        return;
    }
    g_thread = CreateThread(NULL, 0, watch_thread, NULL, 0, NULL);
    if (g_thread == NULL) {
        log_warn("watch: CreateThread failed (%lu)", GetLastError());
        return;
    }
    log_line(0, "watch: F6 arms a write watch on %08X %08X and a call watch on %08X %08X "
                "(diagnostic)", g_address[0], g_address[1], g_address[2], g_address[3]);
}

void watch_stop(void)
{
    if (g_thread != NULL) {
        InterlockedExchange(&g_stop, 1);
        CloseHandle(g_thread);
        g_thread = NULL;
        log_hits();
    }
    /* The handler stays installed: a disarm cannot be guaranteed at process
     * exit, and an orphan single-step must still be swallowed. */
}
