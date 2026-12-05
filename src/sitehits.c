#include "sitehits.h"

#include <windows.h>
#include <string.h>

#include "log.h"
#include "patch.h"

/* Thunk layout (21 bytes, one per counted site):
 *   9C                 pushfd
 *   50                 push eax
 *   A1 <&g_hit_base>   mov eax, [g_hit_base]
 *   F0 FF 80 <i*4>     lock inc dword [eax + i*4]
 *   58                 pop eax
 *   9D                 popfd
 *   E9 <rel32>         jmp <the DLL function the site was bound to> */
#define THUNK_SIZE 24
#define THUNK_JMP 16

static volatile LONG g_hits[2][SH4_SITE_COUNT];
static volatile LONG *volatile g_hit_base = g_hits[0];
static uint8_t *g_thunks;
static const Sh4Site *g_sites;
static int g_count;
static uint8_t g_counted[SH4_SITE_COUNT];
static int g_on;
static int g_index;
static LARGE_INTEGER g_qpf;
static LARGE_INTEGER g_since;
static double g_seconds[2];

static int rate_index(int rate)
{
    return rate > 30 ? 1 : 0;
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* 1 when `address` is executable code of this DLL (a stub or wrapper), not one
 * of its data words (the float operands also point into the DLL). */
static int in_dll_code(uintptr_t address)
{
    MEMORY_BASIC_INFORMATION info;
    HMODULE self = NULL;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)(uintptr_t)&in_dll_code, &self)) {
        return 0;
    }
    if (VirtualQuery((const void *)address, &info, sizeof(info)) != sizeof(info)) {
        return 0;
    }
    if (info.AllocationBase != (void *)self || info.State != MEM_COMMIT) {
        return 0;
    }
    return (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                            PAGE_EXECUTE_WRITECOPY)) != 0;
}

static void elapse(void)
{
    LARGE_INTEGER now;

    QueryPerformanceCounter(&now);
    if (g_qpf.QuadPart > 0) {
        g_seconds[g_index] += (double)(now.QuadPart - g_since.QuadPart) / (double)g_qpf.QuadPart;
    }
    g_since = now;
}

void site_hits_bind(Sh4Site *sites, int count, int rate)
{
    uintptr_t base = (uintptr_t)GetModuleHandleW(NULL);
    int counted = 0;
    int rel = 0;
    int abs = 0;
    DWORD old = 0;
    uint32_t value[SH4_SITE_COUNT];

    if (count > SH4_SITE_COUNT) {
        count = SH4_SITE_COUNT;
    }
    g_thunks = (uint8_t *)VirtualAlloc(NULL, (SIZE_T)count * THUNK_SIZE, MEM_COMMIT | MEM_RESERVE,
                                       PAGE_READWRITE);
    if (g_thunks == NULL) {
        log_warn("site_hits: VirtualAlloc failed (%lu); off", GetLastError());
        return;
    }
    memset(g_thunks, 0xCC, (size_t)count * THUNK_SIZE);

    for (int i = 0; i < count; ++i) {
        Sh4Site *site = &sites[i];
        uintptr_t next = base + site->rva + 4u;
        uint32_t imm;
        uintptr_t target;
        int is_rel;
        uint8_t *t = g_thunks + (size_t)i * THUNK_SIZE;

        if (site->operand == 0 || site->width != 4) {
            continue;
        }
        imm = get_u32(site->patched);
        if (in_dll_code(next + imm)) {
            target = next + imm;
            is_rel = 1;
        } else if (in_dll_code((uintptr_t)imm)) {
            target = (uintptr_t)imm;
            is_rel = 0;
        } else {
            continue;
        }

        t[0] = 0x9C;
        t[1] = 0x50;
        t[2] = 0xA1;
        put_u32(t + 3, (uint32_t)(uintptr_t)&g_hit_base);
        t[7] = 0xF0;
        t[8] = 0xFF;
        t[9] = 0x80;
        put_u32(t + 10, (uint32_t)(i * 4));
        t[14] = 0x58;
        t[15] = 0x9D;
        t[THUNK_JMP] = 0xE9;
        put_u32(t + THUNK_JMP + 1, (uint32_t)(target - ((uintptr_t)t + THUNK_JMP + 5)));

        /* Written into the site only once the thunks are executable. */
        value[i] = is_rel ? (uint32_t)((uintptr_t)t - next) : (uint32_t)(uintptr_t)t;
        g_counted[i] = 1;
        ++counted;
        if (is_rel) {
            ++rel;
        } else {
            ++abs;
        }
    }

    if (!VirtualProtect(g_thunks, (SIZE_T)count * THUNK_SIZE, PAGE_EXECUTE_READ, &old)) {
        log_warn("site_hits: VirtualProtect failed (%lu); off", GetLastError());
        memset(g_counted, 0, sizeof(g_counted));
        return;
    }
    FlushInstructionCache(GetCurrentProcess(), g_thunks, (SIZE_T)count * THUNK_SIZE);
    for (int i = 0; i < count; ++i) {
        if (g_counted[i]) {
            put_u32(sites[i].patched, value[i]);
        }
    }

    g_sites = sites;
    g_count = count;
    g_index = rate_index(rate);
    g_hit_base = g_hits[g_index];
    QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&g_since);
    g_on = 1;
    log_line(0, "site_hits: counting %d sites (%d CALL/JMP, %d callbacks); the rest are data and are "
                "not counted (observe only)", counted, rel, abs);
}

void site_hits_rate(int rate)
{
    int index = rate_index(rate);

    if (!g_on || index == g_index) {
        return;
    }
    elapse();
    g_index = index;
    g_hit_base = g_hits[index];
}

void site_hits_dump(const char *why)
{
    double s30;
    double s60;

    if (!g_on) {
        return;
    }
    elapse();
    s30 = g_seconds[0];
    s60 = g_seconds[1];
    log_line(0, "site_hits (%s): %.0f s at 60 Hz, %.0f s at 30 Hz; per key: sites reached of counted, "
                "hits at 60 / 30 Hz", why, s60, s30);

    for (int knob = 0; knob < SH4_KNOB_COUNT; ++knob) {
        int counted = 0;
        int reached = 0;
        unsigned long long h60 = 0;
        unsigned long long h30 = 0;

        for (int i = 0; i < g_count; ++i) {
            if (!g_counted[i] || g_sites[i].knob != knob) {
                continue;
            }
            ++counted;
            h60 += (unsigned long)g_hits[1][i];
            h30 += (unsigned long)g_hits[0][i];
            if (g_hits[1][i] != 0 || g_hits[0][i] != 0) {
                ++reached;
            }
        }
        if (counted == 0) {
            continue;
        }
        log_line(0, "site_hits: key %-18s %2d/%-2d reached  60 Hz %10llu  30 Hz %10llu", patch_knob_name(knob),
                 reached, counted, h60, h30);
        for (int i = 0; i < g_count; ++i) {
            if (!g_counted[i] || g_sites[i].knob != knob) {
                continue;
            }
            log_line(0, "site_hits:   %-34s VA 0x%08X  60 Hz %10lu  30 Hz %10lu", g_sites[i].id,
                     (unsigned)g_sites[i].va, (unsigned long)g_hits[1][i], (unsigned long)g_hits[0][i]);
        }
    }
}
