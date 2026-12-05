#include "report.h"

#include "ini.h"
#include "log.h"
#include "paths.h"
#include "sh4.h"
#include "sitehits.h"
#include "ticktoggle.h"

#include <share.h>
#include <stdarg.h>
#include <stdint.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Game and player values (build 1.0.0.1; docs/re/BINARY-MAP.md, "Bug report"). */
#define VA_FRAME 0x013DC324u     /* tick counter */
#define VA_FPS 0x005D5248u       /* simulation rate (30/60) */
#define VA_STATE0 0x01236D4Cu    /* top-level game state (0x42D1A0 table) */
#define VA_MENU 0x0107BF54u      /* in-game menu (0 = none) */
#define VA_WORLD 0x00FD5A90u     /* world index 1..12 (0x4FA52B, 0x4F7110) */
#define VA_SCENE 0x00FD5A94u     /* scene within the world (0x4F0A50, 0x52CA00) */
#define VA_HP 0x010A0F28u        /* player HP (float) */
#define VA_HP_MAX 0x010A0F4Cu    /* player max HP (float) */
#define VA_POS 0x010A0F60u       /* player position x/y/z (floats) */
#define VA_PSTATE 0x010A1134u    /* player state (+0x214) */
#define VA_PBLOCK 0x010A1140u    /* player block flag (+0x220) */
#define VA_ANIM 0x010A12D8u      /* player animation id (+0x3B8) */
#define VA_FORWARD 0x010A1A00u   /* forward input per tick (float) */
#define VA_YAW 0x010A0FA4u       /* player body yaw, radians (+0x84): the walk goes along it (0x52D710) */
#define VA_FPCAM_YAW 0x01083514u /* first-person camera yaw, radians (0x4FFA80, 0x4FFDA0 look-at) */
#define VA_CAMERA 0x00FD5AC0u    /* game camera matrix; row 2 (+0x20/+0x28) = forward x/z, +0x34 eye y */

#define POLL_MS 2
#define REPORT_EVENTS 2048
#define SECOND_MAX 64
#define HISTORY_S 60.0
#define LOG_TAIL_BYTES (256 * 1024)

enum {
    F_FPS,
    F_STATE0,
    F_MENU,
    F_WORLD,
    F_SCENE,
    F_PSTATE,
    F_PBLOCK,
    F_ANIM,
    F_HP,
    F_SKEW,
    F_LOOKAT,
    F_ILOCK,
    F_ISTEP,
    F_FADE,
    F_COUNT
};

static const char *const kFieldName[F_COUNT] = {
    "rate", "game state", "menu", "world", "scene", "player state", "player block", "player anim",
    "player hp", "walk vs view (deg, apartment)", "camera look-at",
    "interaction lock", "interaction step", "loop fade state"};

typedef struct Sample {
    uint32_t tick;
    uint32_t field[F_COUNT];
    float hp_max;
    float pos[3];
    float forward;
    float yaw;       /* player body yaw, radians */
    float fpcam;     /* first-person camera yaw, radians */
    uint32_t fade;   /* loop fade level 0xED5770 */
    int32_t sfade[3]; /* event screen fade 0x0137F98C level, 0x0137F990 target, 0x0137F988 speed */
    float cam_x;     /* camera forward x/z */
    float cam_z;
} Sample;

typedef struct Event {
    double t;
    uint32_t tick;
    int field;
    uint32_t old_value;
    uint32_t new_value;
} Event;

typedef struct Second {
    long long index; /* floor(t) */
    unsigned ticks;
    double max_gap;  /* longest time between two ticks, seconds */
    float max_forward;
    int moved;       /* a tick in this second changed x/z */
    float move_x;    /* the last such step */
    float move_z;
    Sample last;
} Second;

static wchar_t g_dir[MAX_PATH];
static HANDLE g_thread;
static volatile LONG g_stop;
static LARGE_INTEGER g_qpf;
static LARGE_INTEGER g_t0;

static Event g_events[REPORT_EVENTS];
static unsigned g_event_count; /* total pushed; the ring holds the last REPORT_EVENTS */
static Second g_seconds[SECOND_MAX];
static unsigned g_second_count;
static unsigned g_reports;
static double g_last_tick_t;

static double now_s(void)
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (double)(now.QuadPart - g_t0.QuadPart) / (double)g_qpf.QuadPart;
}

static uint32_t read_u32(uint32_t va)
{
    __try {
        return *(volatile uint32_t *)(uintptr_t)va;
    } __except (1) {
        return 0;
    }
}

static float as_float(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

/* Body yaw minus the camera's view heading, degrees in (-180, 180], rounded
 * to 15 so a drift shows as one change. Apartment (world 1) only: elsewhere
 * the cameras are fixed and the difference means nothing. */
static int skew_bucket(const Sample *s)
{
    double d;
    if ((int32_t)s->field[F_WORLD] != 1 || (s->cam_x == 0.0f && s->cam_z == 0.0f)) {
        return 0;
    }
    d = (double)s->yaw - atan2((double)s->cam_x, (double)s->cam_z);
    d = fmod(d, 6.283185307179586);
    if (d > 3.141592653589793) {
        d -= 6.283185307179586;
    } else if (d <= -3.141592653589793) {
        d += 6.283185307179586;
    }
    return (int)floor(d * 57.29577951308232 / 15.0 + 0.5) * 15;
}

static void read_sample(Sample *s)
{
    s->tick = read_u32(VA_FRAME);
    s->field[F_FPS] = read_u32(VA_FPS);
    s->field[F_STATE0] = read_u32(VA_STATE0);
    s->field[F_MENU] = read_u32(VA_MENU);
    s->field[F_WORLD] = read_u32(VA_WORLD);
    s->field[F_SCENE] = read_u32(VA_SCENE);
    s->field[F_PSTATE] = read_u32(VA_PSTATE);
    s->field[F_PBLOCK] = read_u32(VA_PBLOCK);
    s->field[F_ANIM] = read_u32(VA_ANIM);
    s->field[F_HP] = read_u32(VA_HP);
    s->hp_max = as_float(read_u32(VA_HP_MAX));
    s->pos[0] = as_float(read_u32(VA_POS));
    s->pos[1] = as_float(read_u32(VA_POS + 4u));
    s->pos[2] = as_float(read_u32(VA_POS + 8u));
    s->forward = as_float(read_u32(VA_FORWARD));
    s->yaw = as_float(read_u32(VA_YAW));
    s->cam_x = as_float(read_u32(VA_CAMERA + 0x20u));
    s->cam_z = as_float(read_u32(VA_CAMERA + 0x28u));
    s->fpcam = as_float(read_u32(VA_FPCAM_YAW));
    s->field[F_SKEW] = (uint32_t)(int32_t)skew_bucket(s);
    s->field[F_LOOKAT] = read_u32(0x010834C0u);  /* 1 while 0x4FFDA0 turns the view to a target */
    s->field[F_ILOCK] = read_u32(0x010835D8u);   /* interaction input lock (0x501320) */
    s->field[F_ISTEP] = read_u32(0x010835DCu);   /* interaction state 0..4 (0x501320) */
    s->field[F_FADE] = read_u32(0x0107BF60u);    /* main-loop fade state machine (0x415110) */
    s->fade = read_u32(0x00ED5770u);             /* its level, 0..0x80 */
    s->sfade[0] = (int32_t)read_u32(0x0137F98Cu); /* event screen fade level (0x565CD0) */
    s->sfade[1] = (int32_t)read_u32(0x0137F990u);
    s->sfade[2] = (int32_t)read_u32(0x0137F988u);
}

static void push_event(double t, uint32_t tick, int field, uint32_t old_value, uint32_t new_value)
{
    Event *e = &g_events[g_event_count % REPORT_EVENTS];
    e->t = t;
    e->tick = tick;
    e->field = field;
    e->old_value = old_value;
    e->new_value = new_value;
    ++g_event_count;
}

static void format_value(char *out, size_t size, int field, uint32_t value)
{
    if (field == F_HP) {
        _snprintf_s(out, size, _TRUNCATE, "%.1f", (double)as_float(value));
    } else {
        _snprintf_s(out, size, _TRUNCATE, "%ld", (long)(int32_t)value);
    }
}

static void line(FILE *f, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);
    fputs("\r\n", f);
}

/* Degrees in (-180, 180] of a direction in the x/z plane, atan2(x, z). */
static double heading_deg(double x, double z)
{
    return atan2(x, z) * 57.29577951308232;
}

static double wrap_deg(double d)
{
    while (d > 180.0) {
        d -= 360.0;
    }
    while (d <= -180.0) {
        d += 360.0;
    }
    return d;
}

static void write_sample(FILE *f, const char *label, const Sample *s)
{
    line(f, "%sworld %ld scene %ld, game state %ld, menu %ld, rate %ld Hz, tick %lu", label,
         (long)(int32_t)s->field[F_WORLD], (long)(int32_t)s->field[F_SCENE],
         (long)(int32_t)s->field[F_STATE0], (long)(int32_t)s->field[F_MENU],
         (long)(int32_t)s->field[F_FPS], (unsigned long)s->tick);
    line(f, "%*splayer hp %.1f/%.1f, state %ld, block %ld, anim %ld, forward %.3f, "
            "pos %.1f %.1f %.1f", (int)strlen(label), "", (double)as_float(s->field[F_HP]), (double)s->hp_max,
         (long)(int32_t)s->field[F_PSTATE], (long)(int32_t)s->field[F_PBLOCK],
         (long)(int32_t)s->field[F_ANIM], (double)s->forward, (double)s->pos[0],
         (double)s->pos[1], (double)s->pos[2]);
    line(f, "%*sfacing: body yaw %.1f deg (%.4f rad), view %.1f deg (%.3f, %.3f), first-person camera yaw %.1f deg",
         (int)strlen(label), "", wrap_deg((double)s->yaw * 57.29577951308232), (double)s->yaw,
         heading_deg(s->cam_x, s->cam_z), (double)s->cam_x, (double)s->cam_z,
         wrap_deg((double)s->fpcam * 57.29577951308232));
}

static void copy_log(FILE *f)
{
    wchar_t path[MAX_PATH];
    FILE *in;
    long size;
    long start = 0;
    static char buffer[16384];
    size_t n;
    if (!sh4_path_join(path, g_dir, SH4_LOG_NAME)) {
        return;
    }
    in = _wfsopen(path, L"rb", _SH_DENYNO);
    if (in == NULL) {
        line(f, "(the log could not be read)");
        return;
    }
    fseek(in, 0, SEEK_END);
    size = ftell(in);
    if (size > LOG_TAIL_BYTES) {
        start = size - LOG_TAIL_BYTES;
        line(f, "(only the last %d KB)", LOG_TAIL_BYTES / 1024);
    }
    fseek(in, start, SEEK_SET);
    while ((n = fread(buffer, 1, sizeof(buffer), in)) > 0) {
        fwrite(buffer, 1, n, f);
    }
    fclose(in);
}

static void write_report(double t, const Sample *now)
{
    SYSTEMTIME st;
    wchar_t name[96];
    wchar_t path[MAX_PATH];
    FILE *f = NULL;
    int user_fast = 1;
    int in_menu = 0;
    int toggle;
    unsigned first;

    GetLocalTime(&st);
    _snwprintf_s(name, sizeof(name) / sizeof(name[0]), _TRUNCATE,
                 L"sh4_60fps_report_%04u-%02u-%02u_%02u-%02u-%02u.txt", st.wYear, st.wMonth,
                 st.wDay, st.wHour, st.wMinute, st.wSecond);
    if (!sh4_path_join(path, g_dir, name) || _wfopen_s(&f, path, L"wb") != 0 || f == NULL) {
        log_warn("report: cannot write %ls", name);
        return;
    }

    line(f, "sh4-60fps %s bug report, %04u-%02u-%02u %02u:%02u:%02u (%.0f s after start)",
         SH4_VERSION, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, t);
    line(f, "Attach this file to your report and say what happened, where, and whether it also");
    line(f, "happens at 30 Hz (F7). A save from just before it helps most.");
    line(f, "");
    toggle = tick_toggle_status(&user_fast, &in_menu);
    if (toggle) {
        line(f, "Rate: F7 choice %s%s", user_fast ? "60 Hz" : "30 Hz",
             in_menu ? ", a menu holds 30 Hz" : "");
    } else {
        line(f, "Rate: the 60/30 Hz switch is not running (see the log below)");
    }
    write_sample(f, "Now: ", now);
    if (t - g_last_tick_t >= 1.0) {
        line(f, "No tick for the last %.1f s (a movie, loading, a pause or a freeze).",
             t - g_last_tick_t);
    }
    line(f, "");

    line(f, "Last %.0f s, one line per second (ticks, longest gap between ticks, state at the end):",
         HISTORY_S);
    first = g_second_count > SECOND_MAX ? g_second_count - SECOND_MAX : 0;
    for (unsigned i = first; i < g_second_count; ++i) {
        const Second *s = &g_seconds[i % SECOND_MAX];
        const Sample *l = &s->last;
        double age = t - (double)s->index;
        char moved[32] = "";
        if (s->moved) {
            _snprintf_s(moved, sizeof(moved), _TRUNCATE, "move %4.0f",
                        heading_deg(s->move_x, s->move_z));
        }
        if (age > HISTORY_S + 1.0) {
            continue;
        }
        line(f, "  %3.0f s ago: %3u ticks gap %4.0f ms | %ld Hz w%ld s%ld gs%ld m%ld | hp %.1f st %ld "
                "anim %ld fwd %.2f pos %.1f %.1f %.1f | body %4.0f view %4.0f fpcam %4.0f | fade %ld/%lu scr %ld>%ld@%ld %s", age, s->ticks, s->max_gap * 1000.0,
             (long)(int32_t)l->field[F_FPS], (long)(int32_t)l->field[F_WORLD],
             (long)(int32_t)l->field[F_SCENE], (long)(int32_t)l->field[F_STATE0],
             (long)(int32_t)l->field[F_MENU], (double)as_float(l->field[F_HP]),
             (long)(int32_t)l->field[F_PSTATE], (long)(int32_t)l->field[F_ANIM],
             (double)s->max_forward, (double)l->pos[0], (double)l->pos[1], (double)l->pos[2],
             wrap_deg((double)l->yaw * 57.29577951308232), heading_deg(l->cam_x, l->cam_z),
             wrap_deg((double)l->fpcam * 57.29577951308232), (long)(int32_t)l->field[F_FADE],
             (unsigned long)l->fade, (long)l->sfade[0], (long)l->sfade[1], (long)l->sfade[2], moved);
    }
    line(f, "");

    line(f, "Changes in the last %.0f s:", HISTORY_S);
    first = g_event_count > REPORT_EVENTS ? g_event_count - REPORT_EVENTS : 0;
    if (first > 0) {
        line(f, "  (older changes dropped)");
    }
    for (unsigned i = first; i < g_event_count; ++i) {
        const Event *e = &g_events[i % REPORT_EVENTS];
        char old_text[32];
        char new_text[32];
        if (t - e->t > HISTORY_S) {
            continue;
        }
        format_value(old_text, sizeof(old_text), e->field, e->old_value);
        format_value(new_text, sizeof(new_text), e->field, e->new_value);
        line(f, "  %7.3f s ago, tick %lu: %s %s -> %s", t - e->t, (unsigned long)e->tick,
             kFieldName[e->field], old_text, new_text);
    }
    line(f, "");

    site_hits_dump("report");
    line(f, "Log so far (sh4_60fps.log):");
    log_line(0, "report: writing %ls", name);
    copy_log(f);
    fclose(f);
    ++g_reports;
    MessageBeep(MB_OK);
}

static int game_has_focus(void)
{
    DWORD pid = 0;
    HWND window = GetForegroundWindow();
    if (window != NULL) {
        GetWindowThreadProcessId(window, &pid);
    }
    return pid == GetCurrentProcessId();
}

static DWORD WINAPI report_thread(LPVOID parameter)
{
    Sample last = {0};
    int have = 0;
    double last_tick_t = 0.0;
    int was_down = 0;
    uint32_t skew_shown = 0;     /* last reported walk-vs-view bucket */
    uint32_t skew_seen = 0;      /* current bucket and since when */
    double skew_since = 0.0;
    (void)parameter;
    while (!g_stop) {
        double t = now_s();
        Sample s;
        int down;
        read_sample(&s);
        if (!have) {
            last = s;
            last_tick_t = t;
            g_last_tick_t = t;
            have = 1;
        }
        for (int i = 0; i < F_COUNT; ++i) {
            if (i != F_SKEW && s.field[i] != last.field[i]) {
                push_event(t, s.tick, i, last.field[i], s.field[i]);
            }
        }
        /* walk vs view: only a value that holds for 0.3 s, so a quick turn
         * (the view one tick behind the body) does not flood the list */
        if (s.field[F_SKEW] != skew_seen) {
            skew_seen = s.field[F_SKEW];
            skew_since = t;
        } else if (skew_seen != skew_shown && t - skew_since >= 0.3) {
            push_event(t, s.tick, F_SKEW, skew_shown, skew_seen);
            skew_shown = skew_seen;
        }
        if (s.tick != last.tick) {
            long long index = (long long)t;
            Second *sec = g_second_count > 0 ? &g_seconds[(g_second_count - 1) % SECOND_MAX] : NULL;
            double gap = t - last_tick_t;
            float forward = s.forward < 0.0f ? -s.forward : s.forward;
            if (sec == NULL || sec->index != index) {
                sec = &g_seconds[g_second_count % SECOND_MAX];
                memset(sec, 0, sizeof(*sec));
                sec->index = index;
                ++g_second_count;
            }
            sec->ticks += s.tick - last.tick;
            if (gap > sec->max_gap) {
                sec->max_gap = gap;
            }
            if (forward > sec->max_forward) {
                sec->max_forward = forward;
            }
            {
                float dx = s.pos[0] - last.pos[0];
                float dz = s.pos[2] - last.pos[2];
                if (dx * dx + dz * dz > 0.01f && dx * dx + dz * dz < 10000.0f) {
                    sec->moved = 1;
                    sec->move_x = dx;
                    sec->move_z = dz;
                }
            }
            sec->last = s;
            last_tick_t = t;
            g_last_tick_t = t;
        }
        last = s;

        down = sh4_hotkey_down(SH4_KEY_REPORT);
        if (down && !was_down && game_has_focus()) {
            write_report(t, &s);
        }
        was_down = down;
        Sleep(POLL_MS);
    }
    return 0;
}

void report_start(const wchar_t *dir)
{
    if (sh4_hotkey(SH4_KEY_REPORT) == 0) {
        return;
    }
    wcsncpy_s(g_dir, MAX_PATH, dir, _TRUNCATE);
    QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&g_t0);
    g_thread = CreateThread(NULL, 0, report_thread, NULL, 0, NULL);
    if (g_thread == NULL) {
        log_warn("report: CreateThread failed (%lu)", GetLastError());
        return;
    }
    log_line(0, "report: key 0x%02X ([keys] report) writes a bug report file (observe only)",
             sh4_hotkey(SH4_KEY_REPORT));
}

void report_stop(void)
{
    if (g_thread != NULL) {
        InterlockedExchange(&g_stop, 1);
        CloseHandle(g_thread);
        g_thread = NULL;
        if (g_reports != 0) {
            log_line(0, "report: %u report(s) written", g_reports);
        }
    }
}
