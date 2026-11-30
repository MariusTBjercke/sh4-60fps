#include "clock.h"

#include "log.h"

#include <stdint.h>
#include <windows.h>

/* Read-only addresses from docs/re/BINARY-MAP.md ("Clock and frame loop" and
 * "The fps global"). The probe never writes them: it exists to read the period
 * the engine stored, not to recompute it. */
#define SH4_VA_PERIOD 0x00610DDCu
#define SH4_VA_QPF 0x0013DC398u
#define SH4_VA_QPC_OK 0x00ECB328u
#define SH4_VA_FPS 0x005D5248u
#define SH4_VA_FRAME 0x0013DC324u

static HANDLE g_thread;
static volatile LONG g_stop;
static LONG g_started;

static uint32_t read_u32(uint32_t address)
{
    return *(const volatile uint32_t *)(uintptr_t)address;
}

static uint64_t read_u64(uint32_t address)
{
    uint64_t low = read_u32(address);
    uint64_t high = read_u32(address + 4);
    return low | (high << 32);
}

static DWORD WINAPI clock_thread(LPVOID parameter)
{
    int expected_fps = (int)(intptr_t)parameter;
    uint32_t period = 0;
    uint32_t start_frame = read_u32(SH4_VA_FRAME);
    int seen_tick = 0;

    /* 0x610DDC is written once, at the top of the main loop, after graphics init,
     * and the frame counter advances only when a tick actually runs. Waiting for
     * the counter to change avoids reading the pre-init .data values (0x610DDC is
     * not 0 before the loop). */
    for (int attempt = 0; attempt < 100; ++attempt) {
        if (g_stop) {
            return 0;
        }
        Sleep(100);
        if (read_u32(SH4_VA_FRAME) != start_frame) {
            seen_tick = 1;
            break;
        }
    }
    if (g_stop) {
        return 0;
    }
    if (!seen_tick) {
        log_warn("clock: the frame counter did not move within 10 s (start=%u); the main loop is "
                 "not running or the game window is not focused", start_frame);
        return 0;
    }

    period = read_u32(SH4_VA_PERIOD);
    {
        uint64_t qpf = read_u64(SH4_VA_QPF);
        uint32_t qpc_ok = read_u32(SH4_VA_QPC_OK);
        uint32_t fps = read_u32(SH4_VA_FPS);
        uint32_t frame = read_u32(SH4_VA_FRAME);
        unsigned long long period_us =
            (qpf != 0) ? ((unsigned long long)period * 1000000ULL) / qpf : 0;

        log_line(0, "clock: period=%u ticks = %llu us, qpf=%llu, qpc_ok=%u", period, period_us,
                 (unsigned long long)qpf, qpc_ok);
        if (qpc_ok == 0) {
            log_warn("clock: QPC is unavailable; the loop uses timeGetTime and period_us is "
                     "meaningless");
        }
        log_line(0, "clock: fps_global=%u expected=%d match=%s dt=%.6f frame=%u", fps, expected_fps,
                 fps == (uint32_t)expected_fps ? "yes" : "no",
                 fps != 0 ? 1.0 / (double)fps : 0.0, frame);
        if (fps != (uint32_t)expected_fps && fps != 0 && qpf != 0 &&
            (unsigned long long)period == qpf / fps) {
            /* period and fps agree: the F7/menu switch ([tick] menus runs the title
             * at 30 Hz) changed the rate before this probe ran, not a failed patch */
            log_line(0, "clock: running at %u Hz at the probe (F7 or menu switch), configured %d",
                     fps, expected_fps);
        } else if (fps != (uint32_t)expected_fps) {
            log_warn("clock: fps_global is %u, not the expected %d; the immediate patch did not "
                     "reach the graphics init", fps, expected_fps);
        }
    }

    return 0;
}

void clock_probe_start(int expected_fps)
{
    if (InterlockedCompareExchange(&g_started, 1, 0) != 0) {
        return;
    }

    g_thread = CreateThread(NULL, 0, clock_thread, (LPVOID)(intptr_t)expected_fps, 0, NULL);
    if (g_thread == NULL) {
        log_warn("clock: CreateThread failed (%lu)", GetLastError());
        return;
    }
    log_line(1, "clock: probe started (expected fps=%d)", expected_fps);
}

void clock_probe_stop(void)
{
    if (g_started == 0) {
        return;
    }

    InterlockedExchange(&g_stop, 1);
    if (g_thread != NULL) {
        WaitForSingleObject(g_thread, 500);
        CloseHandle(g_thread);
        g_thread = NULL;
    }
}
