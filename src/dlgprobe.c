#include "dlgprobe.h"

#include "log.h"

#include <math.h>
#include <stdint.h>
#include <windows.h>

/* Message surface. 0x50B2A0 (show a subtitle line) sets the state 0x108CF60
 * to 8 and the text pointer 0x108CF78; 0x50AE00 clears both. While an actor
 * talks (0x44C3E0 -> 0x4D1E30/0x4D1F60) the line is cleared and shown again
 * every tick, so a one-tick zero is not the end of a line. The owner's 0.9.10
 * run showed 0x108CF7C stays 0 for these lines (docs/re/DIALOGUE.md). */
#define VA_MSG_STATE 0x0108CF60u
#define VA_MSG_TEXT 0x0108CF78u
/* Compiled line scripts 0x4D5E00-0x4D6700. */
#define VA_SCRIPT_STEP 0x00FD1EFCu /* u8 */
#define VA_SCRIPT_WAIT 0x00FD1EFEu /* s16 tick countdown */
#define VA_FRAME 0x013DC324u
#define VA_FPS 0x005D5248u
#define POLL_MS 2u
#define CLEAR_MS 150.0

typedef struct DlgSample {
    uint32_t state;
    uint32_t text;
    uint8_t step;
    int16_t wait;
    uint32_t frame;
    int32_t fps;
} DlgSample;

static HANDLE g_thread;
static volatile LONG g_stop;
static LARGE_INTEGER g_qpf;
static LARGE_INTEGER g_t0;
static unsigned g_lines;

static double now_s(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)(t.QuadPart - g_t0.QuadPart) / (double)g_qpf.QuadPart;
}

static int read_sample(DlgSample *s)
{
    __try {
        s->state = *(volatile uint32_t *)(uintptr_t)VA_MSG_STATE;
        s->text = *(volatile uint32_t *)(uintptr_t)VA_MSG_TEXT;
        s->step = *(volatile uint8_t *)(uintptr_t)VA_SCRIPT_STEP;
        s->wait = *(volatile int16_t *)(uintptr_t)VA_SCRIPT_WAIT;
        s->frame = *(volatile uint32_t *)(uintptr_t)VA_FRAME;
        s->fps = *(volatile int32_t *)(uintptr_t)VA_FPS;
        return 1;
    } __except (1) {
        return 0;
    }
}

/* The first six 16-bit glyph codes of a line: enough to match the same line
 * across a 30 Hz and a 60 Hz run. */
static void text_head(char *out, uint32_t text)
{
    out[0] = '\0';
    if (text == 0) {
        return;
    }
    __try {
        const volatile uint16_t *p = (const volatile uint16_t *)(uintptr_t)text;
        wsprintfA(out, "%04X %04X %04X %04X %04X %04X", p[0], p[1], p[2], p[3], p[4], p[5]);
    } __except (1) {
        lstrcpyA(out, "?");
    }
}

static int to_ms(double seconds)
{
    return (int)(seconds * 1000.0 + 0.5);
}

static DWORD WINAPI dlg_thread(LPVOID parameter)
{
    DlgSample last = {0};
    DlgSample cur = {0};
    uint32_t line = 0;        /* current line (last non-zero text pointer) */
    double line_start = 0.0;  /* when it appeared */
    uint32_t line_frame = 0;
    double zero_since = -1.0; /* when the pointer last went to 0 */
    (void)parameter;

    while (!g_stop && !read_sample(&last)) {
        Sleep(100);
    }

    while (!g_stop) {
        Sleep(POLL_MS);
        if (!read_sample(&cur)) {
            continue;
        }
        double t = now_s();

        if (cur.text != 0) {
            zero_since = -1.0;
            if (cur.text != line) {
                char head[64];
                text_head(head, cur.text);
                ++g_lines;
                if (line != 0) {
                    log_line(0, "dlg: t=%.3f frame=%u fps=%d line %08X after %08X shown=%dms "
                                "(%u ticks) | text %s",
                             t, cur.frame, cur.fps, cur.text, line, to_ms(t - line_start),
                             cur.frame - line_frame, head);
                } else {
                    log_line(0, "dlg: t=%.3f frame=%u fps=%d line %08X | text %s", t, cur.frame,
                             cur.fps, cur.text, head);
                }
                line = cur.text;
                line_start = t;
                line_frame = cur.frame;
            }
        } else if (line != 0) {
            if (zero_since < 0.0) {
                zero_since = t;
            } else if ((t - zero_since) * 1000.0 >= CLEAR_MS) {
                log_line(0, "dlg: t=%.3f frame=%u fps=%d line %08X cleared, shown=%dms (%u ticks)",
                         zero_since, cur.frame, cur.fps, line, to_ms(zero_since - line_start),
                         cur.frame - line_frame);
                line = 0;
                zero_since = -1.0;
            }
        }
        if (cur.step != last.step) {
            log_line(0, "dlg: t=%.3f frame=%u fps=%d script step %u->%u wait=%d",
                     t, cur.frame, cur.fps, last.step, cur.step, cur.wait);
        }
        last = cur;
    }
    return 0;
}

/* [debug] trace1..trace4: log every change of a dword with time and tick
 * (2 ms poll, observe only). Generic helper for timing questions such as the
 * title-menu state cycle. */
#define TRACE_MAX 4
static uint32_t g_trace_addr[TRACE_MAX];
static HANDLE g_trace_thread;
static volatile LONG g_trace_stop;
static unsigned g_trace_lines;

static DWORD WINAPI trace_thread(LPVOID parameter)
{
    uint32_t last[TRACE_MAX];
    int have[TRACE_MAX] = {0, 0, 0, 0};
    double since[TRACE_MAX] = {0.0, 0.0, 0.0, 0.0};
    uint32_t since_tick[TRACE_MAX] = {0, 0, 0, 0};
    (void)parameter;
    while (!g_trace_stop) {
        double t = now_s();
        uint32_t tick = 0;
        int32_t fps = 0;
        __try {
            tick = *(volatile uint32_t *)(uintptr_t)VA_FRAME;
            fps = *(volatile int32_t *)(uintptr_t)VA_FPS;
        } __except (1) {
        }
        for (int i = 0; i < TRACE_MAX; ++i) {
            uint32_t v;
            if (g_trace_addr[i] == 0) {
                continue;
            }
            __try {
                v = *(volatile uint32_t *)(uintptr_t)g_trace_addr[i];
            } __except (1) {
                continue;
            }
            if (!have[i] || v != last[i]) {
                if (have[i] && g_trace_lines < 5000u) {
                    ++g_trace_lines;
                    log_line(0, "trace: t=%.3f tick=%u fps=%d %08X %08X -> %08X after %dms (%u ticks)",
                             t, tick, fps, g_trace_addr[i], last[i], v,
                             (int)((t - since[i]) * 1000.0 + 0.5), tick - since_tick[i]);
                }
                last[i] = v;
                have[i] = 1;
                since[i] = t;
                since_tick[i] = tick;
            }
        }
        Sleep(POLL_MS);
    }
    return 0;
}

void trace_start(const unsigned *addresses)
{
    int any = 0;
    for (int i = 0; i < TRACE_MAX; ++i) {
        g_trace_addr[i] = addresses[i];
        any |= addresses[i] != 0;
    }
    if (!any) {
        return;
    }
    QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&g_t0);
    g_trace_thread = CreateThread(NULL, 0, trace_thread, NULL, 0, NULL);
    if (g_trace_thread != NULL) {
        log_line(0, "trace: logging changes of %08X %08X %08X %08X (observe only)", g_trace_addr[0],
                 g_trace_addr[1], g_trace_addr[2], g_trace_addr[3]);
    }
}

void trace_stop(void)
{
    if (g_trace_thread != NULL) {
        InterlockedExchange(&g_trace_stop, 1);
        CloseHandle(g_trace_thread);
        g_trace_thread = NULL;
    }
}

/* Entity motion census. Slots: base 0x011B6020, stride 0x430, 300 of them
 * (0x553A50); +0x404 the per-tick callback (0x553850), +0x408 the draw object,
 * whose root position is at +0x10/+0x14/+0x18 (0x419DB0/0x419E00). */
#define ENT_BASE 0x011B6020u
#define ENT_STRIDE 0x430u
#define ENT_COUNT 300
#define ENT_MAX_LINES 24
static HANDLE g_ent_thread;
static volatile LONG g_ent_stop;

typedef struct EntSample {
    uint32_t callback;
    uint32_t draw;
    float pos[3];
} EntSample;

static int read_ent(int i, EntSample *s)
{
    uint32_t slot = ENT_BASE + (uint32_t)i * ENT_STRIDE;
    __try {
        s->callback = *(volatile uint32_t *)(uintptr_t)(slot + 0x404u);
        s->draw = *(volatile uint32_t *)(uintptr_t)(slot + 0x408u);
        if (s->callback == 0 || s->draw == 0) {
            return 0;
        }
        s->pos[0] = *(volatile float *)(uintptr_t)(s->draw + 0x10u);
        s->pos[1] = *(volatile float *)(uintptr_t)(s->draw + 0x14u);
        s->pos[2] = *(volatile float *)(uintptr_t)(s->draw + 0x18u);
        return 1;
    } __except (1) {
        return 0;
    }
}

static DWORD WINAPI ent_thread(LPVOID parameter)
{
    static EntSample last[ENT_COUNT];
    static int have[ENT_COUNT];
    double t_last = 0.0;
    uint32_t tick_last = 0;
    int first = 1;
    (void)parameter;
    while (!g_ent_stop) {
        double t = now_s();
        uint32_t tick = 0;
        int32_t fps = 0;
        int lines = 0;
        int moved = 0;
        int live = 0;
        __try {
            tick = *(volatile uint32_t *)(uintptr_t)VA_FRAME;
            fps = *(volatile int32_t *)(uintptr_t)VA_FPS;
        } __except (1) {
        }
        for (int i = 0; i < ENT_COUNT; ++i) {
            EntSample cur;
            if (!read_ent(i, &cur)) {
                have[i] = 0;
                continue;
            }
            ++live;
            if (!first && have[i] && cur.callback == last[i].callback && cur.draw == last[i].draw &&
                tick != tick_last) {
                double dx = cur.pos[0] - last[i].pos[0];
                double dy = cur.pos[1] - last[i].pos[1];
                double dz = cur.pos[2] - last[i].pos[2];
                double d = sqrt(dx * dx + dy * dy + dz * dz);
                if (d > 0.01) {
                    ++moved;
                    if (lines < ENT_MAX_LINES) {
                        ++lines;
                        log_line(0, "ent: t=%.1f fps=%d s%d cb %08X pos %.0f %.0f %.0f speed %.1f/s "
                                    "%.3f/tick",
                                 t, fps, i, cur.callback, cur.pos[0], cur.pos[1], cur.pos[2],
                                 d / (t - t_last), d / (double)(tick - tick_last));
                    }
                }
            }
            last[i] = cur;
            have[i] = 1;
        }
        if (!first) {
            log_line(0, "ent: t=%.1f fps=%d %u ticks/%.2fs, %d live slot(s), %d moved", t, fps,
                     tick - tick_last, t - t_last, live, moved);
        }
        first = 0;
        t_last = t;
        tick_last = tick;
        for (int k = 0; k < 50 && !g_ent_stop; ++k) {
            Sleep(20);
        }
    }
    return 0;
}

void entity_probe_start(void)
{
    QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&g_t0);
    g_ent_thread = CreateThread(NULL, 0, ent_thread, NULL, 0, NULL);
    if (g_ent_thread != NULL) {
        log_line(0, "ent: entity motion census on (slots 0x%08X x %d, once a second; observe only)",
                 ENT_BASE, ENT_COUNT);
    }
}

void entity_probe_stop(void)
{
    if (g_ent_thread != NULL) {
        InterlockedExchange(&g_ent_stop, 1);
        CloseHandle(g_ent_thread);
        g_ent_thread = NULL;
    }
}

void dlg_probe_start(void)
{
    QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&g_t0);
    g_thread = CreateThread(NULL, 0, dlg_thread, NULL, 0, NULL);
    if (g_thread == NULL) {
        log_warn("dlg: CreateThread failed (%lu)", GetLastError());
        return;
    }
    log_line(0, "dlg: dialogue probe on (subtitle text 0x108CF78, script 0xFD1EFC; observe only)");
}

void dlg_probe_stop(void)
{
    if (g_thread != NULL) {
        InterlockedExchange(&g_stop, 1);
        CloseHandle(g_thread);
        g_thread = NULL;
        log_line(0, "dlg: %u subtitle line(s) seen", g_lines);
    }
}
