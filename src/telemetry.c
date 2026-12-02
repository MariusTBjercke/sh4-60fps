#include "telemetry.h"

#include "census.h"
#include "d3d8_api.h"
#include "interp.h"
#include "ini.h"
#include "log.h"
#include "osd.h"
#include "paths.h"
#include "quicksave.h"
#include "replay.h"
#include "sh4.h"

#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <windows.h>

/* Engine values, read-only (docs/re/BINARY-MAP.md). */
#define SH4_VA_TICK_COUNTER 0x013DC324u
#define SH4_VA_PERIOD 0x00610DDCu
#define SH4_VA_QPF 0x0013DC398u
#define SH4_VA_FPS 0x005D5248u
#define SH4_VA_STATE_INDEX 0x01236D48u
#define SH4_VA_STATE_TABLE 0x01236D4Cu

#define SH4_TELEMETRY_MAX_ROWS 3600

typedef struct TelemetryRow {
    double t_ms;
    uint32_t frame;
    uint32_t tick;
    uint32_t period_us;
    uint32_t pre_us;
    uint32_t present_us;
    float dt_used;
    float alpha;
    int state;
} TelemetryRow;

static const char kCsvHeader[] =
    "t_ms,frame,tick,period_us,dt_used,pre_us,present_us,alpha,state,px,py,pz,cx,cy,cz,anim\n";

static TelemetryRow g_rows[SH4_TELEMETRY_MAX_ROWS];
static int g_row_count;
static int g_enabled;
static int g_hook_enabled;
static int g_failed;
static int g_flush_frames;
static int g_last_state;
static int g_f11_down;
static uint32_t g_frame_count;
static unsigned long long g_qpc_start;
static unsigned long long g_qpf;
static unsigned long long g_frame_start;
static int g_frame_open;
static _locale_t g_c_locale;
static wchar_t g_dir[MAX_PATH];
static wchar_t g_csv_path[MAX_PATH];
static wchar_t g_meta_path[MAX_PATH];
static Sh4Config g_config;
static Sh4PatchSummary g_summary;
static char g_exe_sha256[65];
static char g_dll_sha256[65];

static void *g_d3d8_vtable[SH4_D3D8_VTABLE_SIZE];
static void *g_device_vtable[SH4_D3DDEVICE_VTABLE_SIZE];
static Sh4CreateDeviceFn g_original_create_device;
static Sh4PresentFn g_original_present;
static Sh4BeginSceneFn g_original_begin_scene;

static HRESULT WINAPI hook_create_device(void *self, UINT adapter, DWORD device_type,
                                         HWND focus_window, DWORD behavior_flags,
                                         void *presentation_parameters, void **device_out);
static HRESULT WINAPI hook_begin_scene(void *self);
static HRESULT WINAPI hook_present(void *self, const RECT *source, const RECT *dest,
                                   HWND dest_window, const void *dirty_region);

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

static int read_game_state(void)
{
    int index = (int)read_u32(SH4_VA_STATE_INDEX);
    if (index < 0 || index > 31) {
        return -1;
    }
    return (int)read_u32(SH4_VA_STATE_TABLE + (uint32_t)index * 4u);
}

static uint32_t ticks_to_us(unsigned long long ticks, unsigned long long frequency)
{
    if (frequency == 0) {
        return 0;
    }
    return (uint32_t)((ticks * 1000000ULL) / frequency);
}

static void flush_buffer(int force);

static void make_line(char *out, size_t capacity, const TelemetryRow *row)
{
    _snprintf_s_l(out, capacity, _TRUNCATE,
                  "%.3f,%u,%u,%u,%.6f,%u,%u,%.4f,%d,,,,,,,\n",
                  g_c_locale, row->t_ms, row->frame, row->tick, row->period_us, row->dt_used,
                  row->pre_us, row->present_us, row->alpha, row->state);
}

static void write_mark(double t_ms, uint32_t frame)
{
    FILE *file = NULL;
    char line[128];

    if (_wfopen_s(&file, g_csv_path, L"a") != 0 || file == NULL) {
        g_failed = 1;
        log_warn("telemetry: cannot open %ls for the MARK row", g_csv_path);
        return;
    }
    fseek(file, 0, SEEK_END);
    if (ftell(file) == 0) {
        fputs(kCsvHeader, file);
    }
    _snprintf_s_l(line, sizeof(line), _TRUNCATE, "MARK,%.3f,%u,\n", g_c_locale, t_ms, frame);
    fputs(line, file);
    fflush(file);
    fclose(file);
    log_line(0, "telemetry: MARK at frame %u", frame);
}

static void flush_buffer(int force)
{
    FILE *file = NULL;

    if (!g_enabled || g_failed) {
        return;
    }
    if (g_row_count == 0 && !force) {
        return;
    }
    if (_wfopen_s(&file, g_csv_path, L"a") != 0 || file == NULL) {
        g_failed = 1;
        log_warn("telemetry: cannot open %ls; telemetry disabled for this run", g_csv_path);
        return;
    }

    fseek(file, 0, SEEK_END);
    if (ftell(file) == 0) {
        fputs(kCsvHeader, file);
    }

    for (int i = 0; i < g_row_count; ++i) {
        char line[256];
        make_line(line, sizeof(line), &g_rows[i]);
        fputs(line, file);
    }

    fflush(file);
    fclose(file);
    log_line(1, "telemetry: flushed %d rows to %ls", g_row_count, g_csv_path);
    g_row_count = 0;
}

static void write_meta(const SYSTEMTIME *now)
{
    FILE *file = NULL;

    if (_wfopen_s(&file, g_meta_path, L"w") != 0 || file == NULL) {
        log_warn("telemetry: cannot write %ls", g_meta_path);
        return;
    }

    fputs("{\n", file);
    fprintf(file, "  \"tool\": \"sh4-60fps\",\n");
    fprintf(file, "  \"version\": \"%s\",\n", SH4_VERSION);
    fprintf(file, "  \"started\": \"%04u-%02u-%02uT%02u:%02u:%02u\",\n", now->wYear, now->wMonth,
            now->wDay, now->wHour, now->wMinute, now->wSecond);
    fprintf(file, "  \"exe_sha256\": \"%s\",\n", g_exe_sha256);
    fprintf(file, "  \"dll_sha256\": \"%s\",\n", g_dll_sha256);
    fprintf(file, "  \"config\": {\"core_enabled\": %d, \"present_fps\": %d, \"match_dt\": %d, "
                  "\"experimental\": %d, \"interp_camera\": %d, \"interp_actors\": %d, "
                  "\"interp_replay\": %d, \"interp_blend\": %d, \"interp_redraw_targets\": %d, "
                  "\"telemetry_csv\": %d, \"flush_frames\": %d, \"census\": %d},\n",
            g_config.core_enabled, g_config.present_fps, g_config.match_dt, g_config.experimental,
            g_config.interp_camera, g_config.interp_actors, g_config.interp_replay,
            g_config.interp_blend, g_config.interp_redraw_targets,
            g_config.telemetry_csv,
            g_config.telemetry_flush_frames, g_config.telemetry_census);
    fprintf(file, "  \"patches\": {\"total\": %d, \"verified\": %d, \"applied\": %d, "
                  "\"disabled\": %d, \"blocked\": %d, \"verify_failed\": %d, "
                  "\"write_failed\": %d}\n",
            g_summary.total, g_summary.verified, g_summary.applied, g_summary.disabled,
            g_summary.blocked, g_summary.verify_failed, g_summary.write_failed);
    fputs("}\n", file);
    fflush(file);
    fclose(file);
    log_line(1, "telemetry: meta %ls", g_meta_path);
}

/* `replay` is NULL for the game's own Present, whose row gets `alpha`: 0 for
 * the live image, 0.5 when the replay blend (item 07 v1) drew ticks N-1/N
 * halfway over it. For the extra Present of the replay the row gets
 * pre_us = replay time and alpha = 1.0: the image is tick N, unblended. */
static void record_row(unsigned long long present_before, unsigned long long present_after,
                       const ReplayPresent *replay, float alpha)
{
    uint32_t period;
    uint64_t game_qpf;
    uint32_t tick;
    uint32_t fps;
    int state;
    TelemetryRow *row;
    double t_ms;

    if (!g_enabled || g_failed) {
        return;
    }

    period = read_u32(SH4_VA_PERIOD);
    game_qpf = read_u64(SH4_VA_QPF);

    /* 0x610DDC is set at the top of the main loop; presents before that are
     * graphics init, not game frames. */
    if (period == 0 || game_qpf == 0 || g_qpf == 0) {
        return;
    }
    if (g_row_count >= SH4_TELEMETRY_MAX_ROWS) {
        flush_buffer(0);
    }
    if (g_row_count >= SH4_TELEMETRY_MAX_ROWS) {
        return;
    }

    tick = read_u32(SH4_VA_TICK_COUNTER);
    fps = read_u32(SH4_VA_FPS);
    state = read_game_state();
    t_ms = (double)(present_before - g_qpc_start) * 1000.0 / (double)g_qpf;

    row = &g_rows[g_row_count];
    row->t_ms = t_ms;
    row->frame = ++g_frame_count;
    row->tick = tick;
    row->period_us = ticks_to_us(period, game_qpf);
    row->dt_used = fps != 0 ? 1.0f / (float)fps : 0.0f;
    if (replay != NULL) {
        row->pre_us = replay->replay_us;
        row->alpha = 1.0f;
    } else {
        row->pre_us = g_frame_open ? ticks_to_us(present_before - g_frame_start, game_qpf) : 0;
        row->alpha = alpha;
        g_frame_open = 0;
    }
    row->present_us = ticks_to_us(present_after - present_before, game_qpf);
    row->state = state;
    ++g_row_count;
    if (replay != NULL) {
        return;
    }

    if (state != g_last_state) {
        if (g_last_state != -1) {
            flush_buffer(0);
        }
        g_last_state = state;
    }
    if (g_row_count >= g_flush_frames) {
        flush_buffer(0);
    }

    {
        int down = sh4_hotkey_down(SH4_KEY_MARK);
        if (down && !g_f11_down) {
            flush_buffer(0);
            write_mark(t_ms, row->frame);
        }
        g_f11_down = down;
    }
}

static void wrap_device(void *device)
{
    void ***object = (void ***)device;
    void **original;

    if (device == NULL) {
        return;
    }
    original = *object;
    if (original == NULL || original == g_device_vtable) {
        return;
    }
    if (original[SH4_D3DDEVICE_PRESENT] == NULL || original[SH4_D3DDEVICE_BEGIN_SCENE] == NULL) {
        log_warn("telemetry: device vtable is missing Present/BeginScene; not wrapped");
        return;
    }

    memcpy(g_device_vtable, original, sizeof(g_device_vtable));
    census_install(g_device_vtable, original);
    osd_install(original);
    g_original_present = (Sh4PresentFn)original[SH4_D3DDEVICE_PRESENT];
    g_original_begin_scene = (Sh4BeginSceneFn)original[SH4_D3DDEVICE_BEGIN_SCENE];
    g_device_vtable[SH4_D3DDEVICE_PRESENT] = (void *)hook_present;
    g_device_vtable[SH4_D3DDEVICE_BEGIN_SCENE] = (void *)hook_begin_scene;
    replay_install(device, g_device_vtable, original); /* chains on top of the hooks above */
    *object = g_device_vtable;
    log_line(0, "telemetry: device wrapped (Present slot %d, BeginScene slot %d)",
             SH4_D3DDEVICE_PRESENT, SH4_D3DDEVICE_BEGIN_SCENE);
}

static HRESULT WINAPI hook_create_device(void *self, UINT adapter, DWORD device_type,
                                         HWND focus_window, DWORD behavior_flags,
                                         void *presentation_parameters, void **device_out)
{
    HRESULT result = g_original_create_device(self, adapter, device_type, focus_window,
                                              behavior_flags, presentation_parameters, device_out);
    if (SUCCEEDED(result) && device_out != NULL && *device_out != NULL) {
        wrap_device(*device_out);
    }
    return result;
}

static HRESULT WINAPI hook_begin_scene(void *self)
{
    census_on_begin_scene();
    interp_on_begin_scene();
    if (g_enabled && !g_frame_open) {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        g_frame_start = (unsigned long long)now.QuadPart;
        g_frame_open = 1;
    }
    return g_original_begin_scene(self);
}

static HRESULT WINAPI hook_present(void *self, const RECT *source, const RECT *dest,
                                   HWND dest_window, const void *dirty_region)
{
    LARGE_INTEGER before;
    LARGE_INTEGER after;
    HRESULT result;
    float shown;

    shown = replay_before_present(self);
    osd_draw(self);
    QueryPerformanceCounter(&before);
    result = g_original_present(self, source, dest, dest_window, dirty_region);
    QueryPerformanceCounter(&after);

    record_row((unsigned long long)before.QuadPart, (unsigned long long)after.QuadPart, NULL,
               shown);
    census_on_present(read_game_state());
    interp_on_present();
    quicksave_on_frame();
    {
        ReplayPresent extra;
        if (replay_after_present(self, result, (unsigned long long)before.QuadPart,
                                 g_original_present, &extra)) {
            record_row(extra.before, extra.after, &extra, 1.0f);
        }
    }
    return result;
}

void telemetry_configure(const Sh4Config *config, const wchar_t *dll_dir,
                         const char *exe_sha256, const char *dll_sha256,
                         const Sh4PatchSummary *summary)
{
    LARGE_INTEGER frequency;
    LARGE_INTEGER now;
    SYSTEMTIME local;
    wchar_t base[64];
    wchar_t name[80];

    memset(&g_config, 0, sizeof(g_config));
    memset(&g_summary, 0, sizeof(g_summary));
    if (config != NULL) {
        g_config = *config;
    }
    if (summary != NULL) {
        g_summary = *summary;
    }
    if (exe_sha256 != NULL) {
        _snprintf_s(g_exe_sha256, sizeof(g_exe_sha256), _TRUNCATE, "%s", exe_sha256);
    }
    if (dll_sha256 != NULL) {
        _snprintf_s(g_dll_sha256, sizeof(g_dll_sha256), _TRUNCATE, "%s", dll_sha256);
    }

    census_configure(&g_config);
    replay_configure(&g_config);
    if (!g_config.telemetry_csv && !census_enabled()) {
        g_enabled = 0;
        g_hook_enabled = ((g_config.interp_camera && g_config.core_enabled) || replay_enabled() ||
                          quicksave_enabled() || osd_enabled())
                             ? 1
                             : 0;
        return;
    }

    g_hook_enabled = 1;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&now);
    g_qpf = (unsigned long long)frequency.QuadPart;
    g_qpc_start = (unsigned long long)now.QuadPart;
    g_flush_frames = g_config.telemetry_flush_frames > 0 ? g_config.telemetry_flush_frames : 600;
    if (g_flush_frames < 60) {
        log_warn("telemetry: flush_frames=%d would write too often; using 60", g_flush_frames);
        g_flush_frames = 60;
    }
    if (g_c_locale == NULL) {
        g_c_locale = _create_locale(LC_NUMERIC, "C");
    }

    if (g_config.telemetry_dir[0] != L'\0') {
        _snwprintf_s(g_dir, MAX_PATH, _TRUNCATE, L"%s", g_config.telemetry_dir);
    } else if (!sh4_path_join(g_dir, dll_dir, L"telemetry")) {
        log_warn("telemetry: cannot build the default directory; disabled");
        return;
    }

    if (!CreateDirectoryW(g_dir, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) {
        log_warn("telemetry: cannot create %ls (error %lu); disabled", g_dir, GetLastError());
        return;
    }

    GetLocalTime(&local);
    _snwprintf_s(base, ARRAYSIZE(base), _TRUNCATE, L"run-%04u%02u%02u-%02u%02u%02u",
                 local.wYear, local.wMonth, local.wDay, local.wHour, local.wMinute,
                 local.wSecond);
    census_set_output(g_dir, base + 4); /* base is "run-<stamp>" */
    if (!g_config.telemetry_csv) {
        log_line(0, "telemetry: csv off; census only");
        return;
    }
    _snwprintf_s(name, ARRAYSIZE(name), _TRUNCATE, L"%s.csv", base);
    if (!sh4_path_join(g_csv_path, g_dir, name)) {
        log_warn("telemetry: CSV path too long; disabled");
        return;
    }
    _snwprintf_s(name, ARRAYSIZE(name), _TRUNCATE, L"%s.meta.json", base);
    if (!sh4_path_join(g_meta_path, g_dir, name)) {
        log_warn("telemetry: meta path too long; disabled");
        return;
    }

    g_last_state = -1;
    g_enabled = 1;
    write_meta(&local);
    log_line(0, "telemetry: dir %ls", g_dir);
    log_line(0, "telemetry: run %ls", base);
}

void telemetry_wrap_d3d8(void *d3d8)
{
    void ***object = (void ***)d3d8;
    void **original;

    if (!g_hook_enabled || d3d8 == NULL) {
        return;
    }
    original = *object;
    if (original == NULL || original == g_d3d8_vtable) {
        return;
    }

    memcpy(g_d3d8_vtable, original, sizeof(g_d3d8_vtable));
    g_original_create_device = (Sh4CreateDeviceFn)original[SH4_D3D8_CREATE_DEVICE];
    g_d3d8_vtable[SH4_D3D8_CREATE_DEVICE] = (void *)hook_create_device;
    *object = g_d3d8_vtable;
    log_line(1, "telemetry: IDirect3D8 wrapped (CreateDevice slot %d)",
             SH4_D3D8_CREATE_DEVICE);
}

void telemetry_shutdown(void)
{
    replay_shutdown();
    census_shutdown();
    if (g_enabled) {
        flush_buffer(1);
        log_line(0, "telemetry: closed");
    }
    g_enabled = 0;
    g_hook_enabled = 0;
    if (g_c_locale != NULL) {
        _free_locale(g_c_locale);
        g_c_locale = NULL;
    }
}

int telemetry_enabled(void)
{
    return g_enabled;
}
