#include "replay.h"

#include "ini.h"
#include "log.h"

#include <math.h>
#include <string.h>
#include <windows.h>

/* Item 07 replay v0 (docs/plans/items/07-camera-interpolation.md).
 *
 * Why this shape: the scene is drawn inside the simulation tick (Q18), so
 * there is no draw-only entry point to call twice. The census showed one frame
 * is a small, replayable stream: one scene, ~67 draws, static buffers and
 * textures, no locks after a draw, no state blocks, at most 226 KB of UP data
 * (docs/validation/07-d3d8-census-2026-11-28.md).
 *
 * A window is every device call from the end of one game Present to the next
 * game Present (so it starts with the Clear the game issues right after
 * Present, 0x55ADE9). The replay runs inside the game's Present hook, before
 * the game can release anything; bound resources are AddRef'd anyway, in case
 * the game released one during the frame. A shadow of the device state at the
 * window start is restored before the replay, so state the frame inherits
 * from the previous frame is the same in the replay as it was live. */

#define SH4_VA_PERIOD 0x00610DDCu
#define SH4_VA_TICK_COUNTER 0x013DC324u

#define REPLAY_SLOTS SH4_D3DDEVICE_VTABLE_SIZE
#define REPLAY_WORDS (1u << 20)      /* 4 MB command buffer per window */
#define REPLAY_MAX_REFS 4096
#define REPLAY_LOG_EVERY 900u        /* game frames between periodic log lines */

#define RS_COUNT 256
#define TSS_STAGES 8
#define TSS_TYPES 32
#define TEX_STAGES 8
#define STREAMS 16
#define VS_REGS 256
/* v1 blend */
#define REPLAY_MAX_CONSTS 8192        /* SetVertexShaderConstant calls per window */
#define REPLAY_PREV_WORDS (1u << 18)  /* 1 MB of previous-window constants */
#define REPLAY_LOOKAHEAD 128          /* how far the matcher searches the previous window */
#define REPLAY_CUT_COS 0.94f          /* a register row turning more than ~20 deg is a cut */
#define PS_REGS 32

#define D3DFMT_INDEX16 101u

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

enum {
    SLOT_RESET = 14,
    SLOT_COPY_RECTS = 28,
    SLOT_SET_RENDER_TARGET = 31,
    SLOT_GET_RENDER_TARGET = 32,
    SLOT_GET_DEPTH_STENCIL_SURFACE = 33,
    SLOT_BEGIN_SCENE = 34,
    SLOT_END_SCENE = 35,
    SLOT_CLEAR = 36,
    SLOT_SET_TRANSFORM = 37,
    SLOT_SET_VIEWPORT = 40,
    SLOT_SET_RENDER_STATE = 50,
    SLOT_SET_TEXTURE = 61,
    SLOT_SET_TEXTURE_STAGE_STATE = 63,
    SLOT_DRAW_PRIMITIVE = 70,
    SLOT_DRAW_INDEXED_PRIMITIVE = 71,
    SLOT_DRAW_PRIMITIVE_UP = 72,
    SLOT_DRAW_INDEXED_PRIMITIVE_UP = 73,
    SLOT_SET_VERTEX_SHADER = 76,
    SLOT_SET_VERTEX_SHADER_CONSTANT = 79,
    SLOT_SET_STREAM_SOURCE = 83,
    SLOT_SET_INDICES = 85,
    SLOT_SET_PIXEL_SHADER = 88,
    SLOT_SET_PIXEL_SHADER_CONSTANT = 91,
};

/* Why a recorded frame was not replayed; counted and logged once each. */
enum {
    SKIP_NOT_STARTED,   /* the first window began before any Present */
    SKIP_NO_PERIOD,     /* the main loop has not set 0x610DDC, or it is not ~30 Hz */
    SKIP_PRESENT_FAILED,
    SKIP_RESET,
    SKIP_UNSUPPORTED,   /* a state-changing call the recorder does not replay */
    SKIP_OVERFLOW,
    SKIP_REFS,
    SKIP_NO_SCENE,
    SKIP_LATE,          /* the replay ended more than a period after the game Present */
    SKIP_OFF,           /* switched to stock presentation with the hotkey */
    SKIP_COUNT
};

static const char *const kSkipNames[SKIP_COUNT] = {
    "not-started", "no-period", "present-failed", "reset", "unsupported-call",
    "overflow", "refs", "no-scene", "late", "off",
};

/* Why a frame was shown unblended although blend = 1 (v1). */
enum {
    BLEND_OFF,          /* toggled off with the hotkey */
    BLEND_UNREPLAYABLE, /* the window itself cannot be replayed (see the skip reasons) */
    BLEND_NO_PREVIOUS,  /* the previous window was not recorded completely */
    BLEND_TICK,         /* the tick counter did not advance by exactly 1 */
    BLEND_NOTHING,      /* no vertex-shader constants in the window */
    BLEND_STRUCTURE,    /* fewer than half the constant blocks match the previous window */
    BLEND_CUT,          /* more than a fifth of the matched blocks jumped (camera cut) */
    BLEND_COUNT
};

static const char *const kBlendNames[BLEND_COUNT] = {
    "off", "unreplayable", "no-previous", "tick", "nothing", "structure", "cut",
};

/* One SetVertexShaderConstant call of a window: where its data is, and a key
 * made from the draw that follows it, so the same object can be found in the
 * previous window even when draws were added or removed in between. */
typedef struct ConstRef {
    uint32_t offset; /* word index of the data (in g_words, or in g_prev_pool) */
    uint32_t reg;
    uint32_t count;
    uint32_t key;
} ConstRef;

typedef struct Shadow {
    uint32_t rs[RS_COUNT];
    uint8_t rs_known[RS_COUNT];
    uint32_t tss[TSS_STAGES][TSS_TYPES];
    uint8_t tss_known[TSS_STAGES][TSS_TYPES];
    void *tex[TEX_STAGES];
    uint8_t tex_known[TEX_STAGES];
    void *stream[STREAMS];
    uint32_t stride[STREAMS];
    uint8_t stream_known[STREAMS];
    void *ib;
    uint32_t ib_base;
    uint8_t ib_known;
    uint32_t vs;
    uint8_t vs_known;
    uint32_t ps;
    uint8_t ps_known;
    uint32_t vsc[VS_REGS][4];
    uint8_t vsc_known[VS_REGS];
    uint32_t psc[PS_REGS][4];
    uint8_t psc_known[PS_REGS];
    void *rt;
    void *zs;
    uint8_t rt_known;
} Shadow;

typedef HRESULT(WINAPI *NoArgFn)(void *self);
typedef HRESULT(WINAPI *ResetFn)(void *self, void *parameters);
typedef HRESULT(WINAPI *CopyRectsFn)(void *self, void *source, const RECT *rects, UINT count,
                                     void *destination, const POINT *points);
typedef HRESULT(WINAPI *SetRenderTargetFn)(void *self, void *target, void *depth);
typedef HRESULT(WINAPI *GetSurfaceFn)(void *self, void **surface);
typedef HRESULT(WINAPI *ClearFn)(void *self, DWORD count, const void *rects, DWORD flags,
                                 DWORD color, float z, DWORD stencil);
typedef HRESULT(WINAPI *SetTransformFn)(void *self, DWORD state, const void *matrix);
typedef HRESULT(WINAPI *SetViewportFn)(void *self, const void *viewport);
typedef HRESULT(WINAPI *SetRenderStateFn)(void *self, DWORD state, DWORD value);
typedef HRESULT(WINAPI *SetTextureFn)(void *self, DWORD stage, void *texture);
typedef HRESULT(WINAPI *SetTextureStageStateFn)(void *self, DWORD stage, DWORD type, DWORD value);
typedef HRESULT(WINAPI *DrawPrimitiveFn)(void *self, DWORD type, UINT start, UINT count);
typedef HRESULT(WINAPI *DrawIndexedPrimitiveFn)(void *self, DWORD type, UINT min_index,
                                                UINT vertices, UINT start_index, UINT count);
typedef HRESULT(WINAPI *DrawPrimitiveUpFn)(void *self, DWORD type, UINT count, const void *data,
                                           UINT stride);
typedef HRESULT(WINAPI *DrawIndexedPrimitiveUpFn)(void *self, DWORD type, UINT min_index,
                                                  UINT vertices, UINT count,
                                                  const void *index_data, DWORD index_format,
                                                  const void *vertex_data, UINT stride);
typedef HRESULT(WINAPI *SetHandleFn)(void *self, DWORD handle);
typedef HRESULT(WINAPI *SetConstantFn)(void *self, DWORD reg, const void *data, DWORD count);
typedef HRESULT(WINAPI *SetStreamSourceFn)(void *self, UINT stream, void *buffer, UINT stride);
typedef HRESULT(WINAPI *SetIndicesFn)(void *self, void *buffer, UINT base_vertex);
typedef ULONG(WINAPI *RefFn)(void *self);

static int g_enabled;
static int g_installed;
static void *g_device;
static void *g_orig[REPLAY_SLOTS];
/* Read by the naked forwarders below; keep them plain arrays/dwords. */
static void *g_next[REPLAY_SLOTS];
static volatile DWORD g_unsupported_slot; /* slot + 1 of the last unsupported call */
static DWORD g_saved_unsupported;
static int g_in_present;
static uint32_t g_present_calls;

static uint32_t g_words[REPLAY_WORDS];
static uint32_t g_used;
static int g_overflow;
static void *g_refs[REPLAY_MAX_REFS];
static int g_ref_count;
static int g_ref_overflow;
static int g_window_valid;
static int g_reset_seen;
static uint32_t g_scenes;
static uint32_t g_scene_ends;
static uint32_t g_draws;

static Shadow g_live;
static Shadow g_start;

static unsigned long long g_qpf;
static HANDLE g_timer;
static int g_timer_high_resolution;

/* Statistics for the log. */
static uint32_t g_game_frames;
static uint32_t g_replays;
static uint32_t g_skips[SKIP_COUNT];
static int g_skip_logged[SKIP_COUNT];
static unsigned long long g_replay_us_total;
static uint32_t g_replay_us_max;
static unsigned long long g_restored_total;
static uint32_t g_restored_max;
static uint32_t g_words_max;
static int g_refs_max;
static uint32_t g_failed_calls;
static uint32_t g_late_waits;
static int g_logged_first;
static unsigned long long g_present_calls_total;
static uint32_t g_present_calls_max;
static int g_logged_present_calls;
static int g_failed_logged;

/* v1 blend state. */
static int g_blend_configured;
static int g_blend_on;
static int g_replay_on = 1;          /* F9 can switch to stock presentation */
static int g_key_down;
static int g_vsc_dirty;              /* the device holds blended constants */
static uint32_t g_cur_tick;
static ConstRef g_consts[REPLAY_MAX_CONSTS];
static uint32_t g_const_count;
static uint32_t g_const_keyed;
static int g_const_overflow;
static ConstRef g_prev[REPLAY_MAX_CONSTS];
static uint32_t g_prev_pool[REPLAY_PREV_WORDS];
static uint32_t g_prev_count;
static int g_prev_valid;
static uint32_t g_prev_tick;
static int32_t g_match[REPLAY_MAX_CONSTS];  /* index into g_prev, or -1 */
static uint8_t g_blend_block[REPLAY_MAX_CONSTS];
static float g_blend_tmp[VS_REGS * 4];

/* v1 statistics. */
static uint32_t g_blends;
static uint32_t g_blend_skips[BLEND_COUNT];
static int g_blend_skip_logged[BLEND_COUNT];
static unsigned long long g_blend_us_total;
static uint32_t g_blend_us_max;
static unsigned long long g_blocks_total;
static unsigned long long g_blocks_blended;
static unsigned long long g_blocks_unmatched;
static unsigned long long g_blocks_cut;
static int g_logged_first_blend;

static void key_draw(const uint32_t *words, uint32_t n);
static void com_release(void *object);

/* Render-target census (diagnosing the shadow streaks, 0.8.3): which targets
 * a window draws into, whether each is cleared before its first draw, and
 * whether its texture is sampled before or after the window writes it. A
 * target read before it is written carries content from the previous frame,
 * which a replay changes. */
#define RT_MAX 16
#define TEX_CACHE 128
#define D3DRS_STENCILENABLE 52u
#define D3DCLEAR_STENCIL 4u
#define STENCIL_COMBOS 6

/* One stencil configuration seen on draws into a target: D3DRS 53..59
 * (fail, zfail, pass, func, ref, mask, writemask). */
typedef struct StencilCombo {
    uint32_t rs[7];
    unsigned long long draws;
    unsigned long long uncleared; /* draws before any stencil Clear in their window */
} StencilCombo;

typedef struct RtInfo {
    void *surface;
    uint32_t desc[8];
    uint32_t windows;          /* windows that drew into or set it */
    unsigned long long draws;
    unsigned long long clears;
    unsigned long long copies; /* CopyRects with it as the destination */
    uint32_t clear_flags;      /* union of Clear flags used on it */
    uint32_t cleared_first;    /* windows where a Clear came before its first draw */
    uint32_t read_before;      /* windows where its texture was sampled before it was written */
    uint32_t read_after;       /* windows where it was sampled after being written */
    uint32_t stencil_windows;  /* windows with a stencil-enabled draw into it */
    StencilCombo combos[STENCIL_COMBOS];
    int combo_count;
    int combo_overflow;
    /* per window */
    uint8_t used;
    uint8_t written;
    uint8_t cleared_before_draw;
    uint8_t sampled_before;
    uint8_t sampled_after;
    uint8_t stencil;
} RtInfo;

static RtInfo g_rts[RT_MAX];
static int g_rt_count;
static int g_rt_overflow;
static void *g_rec_rt;          /* the render target while recording */
static int g_win_stencil_cleared; /* a Clear with D3DCLEAR_STENCIL ran in this window */
static uint32_t g_stencil_draw_windows;      /* windows with a stencil-enabled draw */
static uint32_t g_stencil_uncleared_windows; /* ... of them, one before any stencil Clear */
static int g_win_stencil_draw;
static int g_win_stencil_uncleared;
static struct {
    void *texture;
    void *surface;              /* level 0, weak; NULL if not a 2D texture */
} g_tex_cache[TEX_CACHE];
static int g_tex_cache_count;
static int g_tex_cache_next;

/* Which offscreen render targets the replay leaves as the live frame drew
 * them (it skips their draws and clears). Redrawing all of them caused the
 * shadow streaks seen outdoors (0.8.3 owner run); keeping all of them makes
 * the full-screen effects (the stencil-masked screen blur, 0x4037A0) lag the
 * blended pose by half a tick (0.8.4 owner run). Redrawing the full-screen
 * ones alone streaks, the small ones alone does not (0.8.6 owner run), so
 * KEEP_FULL is the default (0.8.7). F8 cycles the modes. */
enum {
    KEEP_ALL,          /* redraw no offscreen target (0.8.4 default) */
    KEEP_SMALL,        /* redraw full-screen targets, keep the smaller ones */
    KEEP_FULL,         /* redraw the smaller targets, keep the full-screen ones */
    KEEP_NONE,         /* redraw every offscreen target (before 0.8.4) */
    KEEP_MODES
};
static const char *const k_keep_names[KEEP_MODES] = {
    "keep all offscreen targets",
    "redraw full-screen targets only",
    "redraw small targets only",
    "redraw all offscreen targets",
};
static int g_keep_mode = KEEP_FULL;
static int g_keep_start = KEEP_FULL; /* the configured mode; the marker shows the others */
static int g_key8_down;
static unsigned long long g_kept_calls;
static unsigned long long g_kept_by_mode[KEEP_MODES];

/* CopyRects diagnostics. */
static uint32_t g_live_copy_failed;     /* the game's own CopyRects failed */
static uint32_t g_copy_failed_as_live;  /* replayed CopyRects failed where the live one did */
static uint32_t g_copy_failed_only;     /* replayed CopyRects failed, the live one did not */

typedef HRESULT(WINAPI *GetDescFn)(void *self, void *desc);

/* D3DSURFACE_DESC (D3D8): format, type, usage, pool, size, multisample,
 * width, height. Surface method 8 is GetDesc. */
static void describe_surface(void *surface, uint32_t out[8])
{
    memset(out, 0, 8 * sizeof(uint32_t));
    if (surface != NULL) {
        ((GetDescFn)(*(void ***)surface)[8])(surface, out);
    }
}

static RtInfo *rt_find(void *surface, int add)
{
    if (surface == NULL) {
        return NULL;
    }
    for (int i = 0; i < g_rt_count; ++i) {
        if (g_rts[i].surface == surface) {
            return &g_rts[i];
        }
    }
    if (!add) {
        return NULL;
    }
    if (g_rt_count >= RT_MAX) {
        g_rt_overflow = 1;
        return NULL;
    }
    memset(&g_rts[g_rt_count], 0, sizeof(g_rts[0]));
    g_rts[g_rt_count].surface = surface;
    describe_surface(surface, g_rts[g_rt_count].desc);
    return &g_rts[g_rt_count++];
}

typedef ULONG(WINAPI *GetTypeFn)(void *self);
typedef HRESULT(WINAPI *GetSurfaceLevelFn)(void *self, UINT level, void **surface);

/* Level 0 of a 2D texture, as a weak pointer (cached). IDirect3DResource8
 * method 10 is GetType (D3DRTYPE_TEXTURE = 3); IDirect3DTexture8 method 15
 * is GetSurfaceLevel. */
static void *texture_surface(void *texture)
{
    void *surface = NULL;
    int slot;
    for (int i = 0; i < g_tex_cache_count; ++i) {
        if (g_tex_cache[i].texture == texture) {
            return g_tex_cache[i].surface;
        }
    }
    if (((GetTypeFn)(*(void ***)texture)[10])(texture) == 3u &&
        SUCCEEDED(((GetSurfaceLevelFn)(*(void ***)texture)[15])(texture, 0, &surface)) &&
        surface != NULL) {
        com_release(surface);
    } else {
        surface = NULL;
    }
    if (g_tex_cache_count < TEX_CACHE) {
        slot = g_tex_cache_count++;
    } else {
        slot = g_tex_cache_next;
        g_tex_cache_next = (g_tex_cache_next + 1) % TEX_CACHE;
    }
    g_tex_cache[slot].texture = texture;
    g_tex_cache[slot].surface = surface;
    return surface;
}

/* Called from the recording draw hooks. */
static void rt_note_draw(void)
{
    RtInfo *target = rt_find(g_rec_rt, 1);
    for (int stage = 0; stage < TEX_STAGES; ++stage) {
        RtInfo *source;
        if (!g_live.tex_known[stage] || g_live.tex[stage] == NULL) {
            continue;
        }
        source = rt_find(texture_surface(g_live.tex[stage]), 0);
        if (source != NULL) {
            if (source->written) {
                source->sampled_after = 1;
            } else {
                source->sampled_before = 1;
            }
            source->used = 1;
        }
    }
    if (target != NULL) {
        ++target->draws;
        target->written = 1;
        target->used = 1;
        if (g_live.rs_known[D3DRS_STENCILENABLE] && g_live.rs[D3DRS_STENCILENABLE]) {
            uint32_t rs[7];
            StencilCombo *combo = NULL;
            target->stencil = 1;
            g_win_stencil_draw = 1;
            if (!g_win_stencil_cleared) {
                g_win_stencil_uncleared = 1;
            }
            for (int i = 0; i < 7; ++i) {
                rs[i] = g_live.rs_known[53 + i] ? g_live.rs[53 + i] : 0xFFFFFFFFu;
            }
            for (int i = 0; i < target->combo_count; ++i) {
                if (memcmp(target->combos[i].rs, rs, sizeof(rs)) == 0) {
                    combo = &target->combos[i];
                    break;
                }
            }
            if (combo == NULL && target->combo_count < STENCIL_COMBOS) {
                combo = &target->combos[target->combo_count++];
                memcpy(combo->rs, rs, sizeof(rs));
            }
            if (combo != NULL) {
                ++combo->draws;
                combo->uncleared += !g_win_stencil_cleared;
            } else {
                target->combo_overflow = 1;
            }
        }
    }
}

/* A CopyRects destination is written as well (the screen grab 0x4036E0
 * copies the backbuffer into a screen-size texture). */
static void rt_note_copy(void *destination)
{
    RtInfo *target = rt_find(destination, 1);
    if (target != NULL) {
        ++target->copies;
        target->written = 1;
        target->used = 1;
    }
}

/* Whether the replay leaves this target as the live frame drew it. */
static int keep_target(void *target)
{
    const RtInfo *info;
    const RtInfo *start;
    int full;
    if (g_keep_mode == KEEP_NONE || target == NULL || !g_start.rt_known ||
        target == g_start.rt) {
        return 0;
    }
    if (g_keep_mode == KEEP_ALL) {
        return 1;
    }
    info = rt_find(target, 1);
    start = rt_find(g_start.rt, 1);
    full = info != NULL && start != NULL && info->desc[6] >= start->desc[6] &&
           info->desc[7] >= start->desc[7];
    return g_keep_mode == KEEP_SMALL ? !full : full;
}

static void rt_note_clear(DWORD flags)
{
    RtInfo *target = rt_find(g_rec_rt, 1);
    if (target != NULL) {
        ++target->clears;
        target->clear_flags |= flags;
        target->used = 1;
        if (flags & D3DCLEAR_STENCIL) {
            g_win_stencil_cleared = 1;
        }
        if (!target->written) {
            target->cleared_before_draw = 1;
        }
    }
}

static void rt_end_window(void)
{
    for (int i = 0; i < g_rt_count; ++i) {
        RtInfo *r = &g_rts[i];
        if (r->used) {
            ++r->windows;
            r->cleared_first += r->cleared_before_draw;
            r->read_before += r->sampled_before;
            r->read_after += r->sampled_after;
            r->stencil_windows += r->stencil;
        }
        r->used = 0;
        r->written = 0;
        r->cleared_before_draw = 0;
        r->sampled_before = 0;
        r->sampled_after = 0;
        r->stencil = 0;
    }
    g_stencil_draw_windows += (uint32_t)g_win_stencil_draw;
    g_stencil_uncleared_windows += (uint32_t)g_win_stencil_uncleared;
    g_win_stencil_cleared = 0;
    g_win_stencil_draw = 0;
    g_win_stencil_uncleared = 0;
}

static void rt_log(void)
{
    for (int i = 0; i < g_rt_count; ++i) {
        const RtInfo *r = &g_rts[i];
        if (r->windows == 0) {
            continue;
        }
        log_line(0,
                 "replay: target %08X%s fmt %u usage 0x%X pool %u %ux%u: in %u windows, "
                 "%.1f draws, %.1f clears and %.1f copies in per window (flags 0x%X), cleared "
                 "before drawing in %u, sampled before written in %u, after written in %u, "
                 "stencil in %u",
                 (uint32_t)(uintptr_t)r->surface,
                 g_start.rt_known && r->surface == g_start.rt ? " (window start)" : "",
                 r->desc[0], r->desc[2], r->desc[3], r->desc[6], r->desc[7], r->windows,
                 (double)r->draws / (double)r->windows, (double)r->clears / (double)r->windows,
                 (double)r->copies / (double)r->windows, r->clear_flags, r->cleared_first, r->read_before, r->read_after,
                 r->stencil_windows);
        for (int c = 0; c < r->combo_count; ++c) {
            const StencilCombo *k = &r->combos[c];
            log_line(0,
                     "replay:   stencil fail %u zfail %u pass %u func %u ref 0x%X mask 0x%X "
                     "writemask 0x%X: %llu draws, %llu before a stencil clear",
                     k->rs[0], k->rs[1], k->rs[2], k->rs[3], k->rs[4], k->rs[5], k->rs[6],
                     k->draws, k->uncleared);
        }
        if (r->combo_overflow) {
            log_line(0, "replay:   more than %d stencil setups; the rest are not listed",
                     STENCIL_COMBOS);
        }
    }
    log_line(0, "replay: windows with stencil draws %u, of them with a draw before any stencil "
                "clear %u", g_stencil_draw_windows, g_stencil_uncleared_windows);
    if (g_rt_overflow) {
        log_line(0, "replay: more than %d render targets; the rest are not listed", RT_MAX);
    }
}

static void log_copy_failure(const uint32_t *p, const RECT *rects, const POINT *points,
                             HRESULT result, int blend)
{
    uint32_t src[8];
    uint32_t dst[8];
    ++g_copy_failed_only;
    if (g_copy_failed_only > 3u) {
        return;
    }
    describe_surface((void *)(uintptr_t)p[0], src);
    describe_surface((void *)(uintptr_t)p[1], dst);
    log_line(0,
             "replay: CopyRects failed in a%s replay (0x%08lX) at game frame %u, live 0x%08lX: "
             "src %08X fmt %u type %u usage 0x%X pool %u %ux%u ms %u, dst %08X fmt %u type %u "
             "usage 0x%X pool %u %ux%u ms %u, %u rects%s",
             blend ? " blended" : "n exact", (unsigned long)result, g_game_frames + 1u,
             (unsigned long)p[5], p[0], src[0], src[1], src[2], src[3], src[6], src[7], src[5],
             p[1], dst[0], dst[1], dst[2], dst[3], dst[6], dst[7], dst[5], p[2],
             rects == NULL ? " (whole surface)" : "");
    if (rects != NULL) {
        log_line(0, "replay:   rect 0: %ld,%ld-%ld,%ld point %ld,%ld", rects[0].left, rects[0].top,
                 rects[0].right, rects[0].bottom, points != NULL ? points[0].x : 0L,
                 points != NULL ? points[0].y : 0L);
    }
}

static void com_add_ref(void *object)
{
    ((RefFn)(*(void ***)object)[1])(object);
}

static void com_release(void *object)
{
    ((RefFn)(*(void ***)object)[2])(object);
}

static void hold(void *object)
{
    if (object == NULL) {
        return;
    }
    if (g_ref_count >= REPLAY_MAX_REFS) {
        g_ref_overflow = 1;
        return;
    }
    com_add_ref(object);
    g_refs[g_ref_count++] = object;
}

static void release_refs(void)
{
    for (int i = 0; i < g_ref_count; ++i) {
        com_release(g_refs[i]);
    }
    g_ref_count = 0;
    g_ref_overflow = 0;
}

static uint32_t *emit(uint32_t op, uint32_t payload)
{
    uint32_t *words;
    if (g_overflow) {
        return NULL;
    }
    if (payload > 0xFFFFFFu || g_used + 1u + payload > REPLAY_WORDS) {
        g_overflow = 1;
        return NULL;
    }
    g_words[g_used] = op | (payload << 8);
    words = &g_words[g_used + 1u];
    g_used += 1u + payload;
    return words;
}

static uint32_t words_for(uint32_t bytes)
{
    return (bytes + 3u) / 4u;
}

static uint32_t vertices_for(DWORD type, UINT count)
{
    switch (type) {
    case 1: return count;          /* D3DPT_POINTLIST */
    case 2: return count * 2u;     /* D3DPT_LINELIST */
    case 3: return count + 1u;     /* D3DPT_LINESTRIP */
    case 4: return count * 3u;     /* D3DPT_TRIANGLELIST */
    case 5:                        /* D3DPT_TRIANGLESTRIP */
    case 6: return count + 2u;     /* D3DPT_TRIANGLEFAN */
    default: return 0;
    }
}

static void query_targets(void *device, Shadow *shadow)
{
    void *target = NULL;
    void *depth = NULL;

    shadow->rt_known = 0;
    if (g_orig[SLOT_GET_RENDER_TARGET] == NULL || g_orig[SLOT_GET_DEPTH_STENCIL_SURFACE] == NULL) {
        return;
    }
    if (FAILED(((GetSurfaceFn)g_orig[SLOT_GET_RENDER_TARGET])(device, &target)) || target == NULL) {
        return;
    }
    if (FAILED(((GetSurfaceFn)g_orig[SLOT_GET_DEPTH_STENCIL_SURFACE])(device, &depth))) {
        depth = NULL; /* no depth buffer is a valid state */
    }
    /* Weak pointers: the device keeps its targets alive; holding them here
     * would make Reset fail. */
    shadow->rt = target;
    shadow->zs = depth;
    shadow->rt_known = 1;
    com_release(target);
    if (depth != NULL) {
        com_release(depth);
    }
}

static void forget_state(void *device)
{
    memset(&g_live, 0, sizeof(g_live));
    query_targets(device, &g_live);
}

/* Calls that arrive while the game's Present (or the extra one) runs come from
 * the layers below us (framework, overlay), not from the game's frame: they
 * are forwarded untouched, neither recorded nor shadowed, and counted. */
static int recording(void *self)
{
    if (self != g_device) {
        return 0;
    }
    if (g_in_present) {
        ++g_present_calls;
        return 0;
    }
    return 1;
}

static int tracking(void *self)
{
    return self == g_device && !g_in_present;
}

/* ---- Unsupported state-changing slots: mark the window, forward unchanged. */

#define REPLAY_UNSUPPORTED(n)                                                                     \
    static __declspec(naked) void replay_unsupported_##n(void)                                    \
    {                                                                                             \
        __asm mov dword ptr [g_unsupported_slot], n + 1                                           \
        __asm jmp dword ptr [g_next + 4 * n]                                                      \
    }

REPLAY_UNSUPPORTED(39) /* MultiplyTransform */
REPLAY_UNSUPPORTED(42) /* SetMaterial */
REPLAY_UNSUPPORTED(44) /* SetLight */
REPLAY_UNSUPPORTED(46) /* LightEnable */
REPLAY_UNSUPPORTED(48) /* SetClipPlane */
REPLAY_UNSUPPORTED(52) /* BeginStateBlock */
REPLAY_UNSUPPORTED(53) /* EndStateBlock */
REPLAY_UNSUPPORTED(54) /* ApplyStateBlock */
REPLAY_UNSUPPORTED(55) /* CaptureStateBlock */
REPLAY_UNSUPPORTED(57) /* CreateStateBlock */
REPLAY_UNSUPPORTED(58) /* SetClipStatus */
REPLAY_UNSUPPORTED(66) /* SetPaletteEntries */
REPLAY_UNSUPPORTED(68) /* SetCurrentTexturePalette */
REPLAY_UNSUPPORTED(74) /* ProcessVertices */
REPLAY_UNSUPPORTED(78) /* DeleteVertexShader */
REPLAY_UNSUPPORTED(90) /* DeletePixelShader */
REPLAY_UNSUPPORTED(94) /* DrawRectPatch */
REPLAY_UNSUPPORTED(95) /* DrawTriPatch */
REPLAY_UNSUPPORTED(96) /* DeletePatch */

/* ---- Recording hooks: shadow, record, forward. */

static HRESULT WINAPI hook_reset(void *self, void *parameters)
{
    HRESULT result;
    if (self == g_device) {
        /* Reset fails while extra references to default-pool resources
         * exist, and it resets every device state. */
        release_refs();
        g_reset_seen = 1;
        memset(&g_live, 0, sizeof(g_live));
        memset(&g_start, 0, sizeof(g_start));
        g_tex_cache_count = 0;
        g_tex_cache_next = 0;
        g_rec_rt = NULL;
    }
    result = ((ResetFn)g_next[SLOT_RESET])(self, parameters);
    if (self == g_device && SUCCEEDED(result)) {
        query_targets(self, &g_live);
    }
    return result;
}

/* CopyRects record: source, destination, count, has-rects, has-points, the
 * live call's result, then the rects and points. */
#define COPY_RECTS_HEADER 6u

static HRESULT WINAPI hook_copy_rects(void *self, void *source, const RECT *rects, UINT count,
                                      void *destination, const POINT *points)
{
    uint32_t *p = NULL;
    HRESULT result;
    if (recording(self)) {
        uint32_t rect_words = rects != NULL ? count * 4u : 0u;
        uint32_t point_words = points != NULL ? count * 2u : 0u;
        p = emit(SLOT_COPY_RECTS, COPY_RECTS_HEADER + rect_words + point_words);
        if (p != NULL) {
            p[0] = (uint32_t)(uintptr_t)source;
            p[1] = (uint32_t)(uintptr_t)destination;
            p[2] = count;
            p[3] = rects != NULL;
            p[4] = points != NULL;
            p[5] = 0;
            if (rect_words != 0) {
                memcpy(&p[COPY_RECTS_HEADER], rects, rect_words * 4u);
            }
            if (point_words != 0) {
                memcpy(&p[COPY_RECTS_HEADER + rect_words], points, point_words * 4u);
            }
        }
        hold(source);
        hold(destination);
        rt_note_copy(destination);
    }
    result = ((CopyRectsFn)g_next[SLOT_COPY_RECTS])(self, source, rects, count, destination, points);
    if (p != NULL) {
        p[5] = (uint32_t)result;
        if (FAILED(result)) {
            ++g_live_copy_failed;
        }
    }
    return result;
}

static HRESULT WINAPI hook_set_render_target(void *self, void *target, void *depth)
{
    HRESULT result;
    if (recording(self)) {
        uint32_t *p = emit(SLOT_SET_RENDER_TARGET, 2);
        if (p != NULL) {
            p[0] = (uint32_t)(uintptr_t)target;
            p[1] = (uint32_t)(uintptr_t)depth;
        }
        hold(target);
        hold(depth);
    }
    result = ((SetRenderTargetFn)g_next[SLOT_SET_RENDER_TARGET])(self, target, depth);
    if (tracking(self) && SUCCEEDED(result)) {
        if (target != NULL) {
            g_live.rt = target; /* NULL keeps the current colour buffer */
            g_rec_rt = target;
        }
        g_live.zs = depth;
        g_live.rt_known = g_live.rt != NULL;
    }
    return result;
}

static HRESULT WINAPI hook_begin_scene(void *self)
{
    if (recording(self)) {
        emit(SLOT_BEGIN_SCENE, 0);
        ++g_scenes;
    }
    return ((NoArgFn)g_next[SLOT_BEGIN_SCENE])(self);
}

static HRESULT WINAPI hook_end_scene(void *self)
{
    if (recording(self)) {
        emit(SLOT_END_SCENE, 0);
        ++g_scene_ends;
    }
    return ((NoArgFn)g_next[SLOT_END_SCENE])(self);
}

static HRESULT WINAPI hook_clear(void *self, DWORD count, const void *rects, DWORD flags,
                                 DWORD color, float z, DWORD stencil)
{
    if (recording(self)) {
        uint32_t rect_words = rects != NULL ? count * 4u : 0u; /* D3DRECT is 4 LONGs */
        uint32_t *p = emit(SLOT_CLEAR, 6u + rect_words);
        if (p != NULL) {
            p[0] = count;
            p[1] = flags;
            p[2] = color;
            memcpy(&p[3], &z, 4);
            p[4] = stencil;
            p[5] = rects != NULL;
            if (rect_words != 0) {
                memcpy(&p[6], rects, rect_words * 4u);
            }
        }
        rt_note_clear(flags);
    }
    return ((ClearFn)g_next[SLOT_CLEAR])(self, count, rects, flags, color, z, stencil);
}

static HRESULT WINAPI hook_set_transform(void *self, DWORD state, const void *matrix)
{
    if (recording(self)) {
        uint32_t *p = emit(SLOT_SET_TRANSFORM, matrix != NULL ? 17u : 1u);
        if (p != NULL) {
            p[0] = state;
            if (matrix != NULL) {
                memcpy(&p[1], matrix, 64);
            }
        }
    }
    return ((SetTransformFn)g_next[SLOT_SET_TRANSFORM])(self, state, matrix);
}

static HRESULT WINAPI hook_set_viewport(void *self, const void *viewport)
{
    if (recording(self)) {
        uint32_t *p = emit(SLOT_SET_VIEWPORT, viewport != NULL ? 6u : 0u);
        if (p != NULL && viewport != NULL) {
            memcpy(p, viewport, 24); /* D3DVIEWPORT8 */
        }
    }
    return ((SetViewportFn)g_next[SLOT_SET_VIEWPORT])(self, viewport);
}

static HRESULT WINAPI hook_set_render_state(void *self, DWORD state, DWORD value)
{
    HRESULT result;
    if (recording(self)) {
        uint32_t *p = emit(SLOT_SET_RENDER_STATE, 2);
        if (p != NULL) {
            p[0] = state;
            p[1] = value;
        }
    }
    result = ((SetRenderStateFn)g_next[SLOT_SET_RENDER_STATE])(self, state, value);
    if (tracking(self) && SUCCEEDED(result) && state < RS_COUNT) {
        g_live.rs[state] = value;
        g_live.rs_known[state] = 1;
    }
    return result;
}

static HRESULT WINAPI hook_set_texture(void *self, DWORD stage, void *texture)
{
    HRESULT result;
    if (recording(self)) {
        uint32_t *p = emit(SLOT_SET_TEXTURE, 2);
        if (p != NULL) {
            p[0] = stage;
            p[1] = (uint32_t)(uintptr_t)texture;
        }
        hold(texture);
    }
    result = ((SetTextureFn)g_next[SLOT_SET_TEXTURE])(self, stage, texture);
    if (tracking(self) && SUCCEEDED(result) && stage < TEX_STAGES) {
        g_live.tex[stage] = texture;
        g_live.tex_known[stage] = 1;
    }
    return result;
}

static HRESULT WINAPI hook_set_texture_stage_state(void *self, DWORD stage, DWORD type,
                                                   DWORD value)
{
    HRESULT result;
    if (recording(self)) {
        uint32_t *p = emit(SLOT_SET_TEXTURE_STAGE_STATE, 3);
        if (p != NULL) {
            p[0] = stage;
            p[1] = type;
            p[2] = value;
        }
    }
    result = ((SetTextureStageStateFn)g_next[SLOT_SET_TEXTURE_STAGE_STATE])(self, stage, type,
                                                                            value);
    if (tracking(self) && SUCCEEDED(result) && stage < TSS_STAGES && type < TSS_TYPES) {
        g_live.tss[stage][type] = value;
        g_live.tss_known[stage][type] = 1;
    }
    return result;
}

static HRESULT WINAPI hook_draw_primitive(void *self, DWORD type, UINT start, UINT count)
{
    if (recording(self)) {
        uint32_t *p = emit(SLOT_DRAW_PRIMITIVE, 3);
        if (p != NULL) {
            p[0] = type;
            p[1] = start;
            p[2] = count;
        }
        {
            uint32_t key[] = {SLOT_DRAW_PRIMITIVE, type, start, count,
                              (uint32_t)(uintptr_t)g_live.stream[0], g_live.stride[0], g_live.vs};
            key_draw(key, sizeof(key) / sizeof(key[0]));
        }
        rt_note_draw();
        ++g_draws;
    }
    return ((DrawPrimitiveFn)g_next[SLOT_DRAW_PRIMITIVE])(self, type, start, count);
}

static HRESULT WINAPI hook_draw_indexed_primitive(void *self, DWORD type, UINT min_index,
                                                  UINT vertices, UINT start_index, UINT count)
{
    if (recording(self)) {
        uint32_t *p = emit(SLOT_DRAW_INDEXED_PRIMITIVE, 5);
        if (p != NULL) {
            p[0] = type;
            p[1] = min_index;
            p[2] = vertices;
            p[3] = start_index;
            p[4] = count;
        }
        {
            uint32_t key[] = {SLOT_DRAW_INDEXED_PRIMITIVE, type, min_index, vertices, start_index,
                              count, (uint32_t)(uintptr_t)g_live.stream[0],
                              (uint32_t)(uintptr_t)g_live.ib, g_live.ib_base, g_live.vs};
            key_draw(key, sizeof(key) / sizeof(key[0]));
        }
        rt_note_draw();
        ++g_draws;
    }
    return ((DrawIndexedPrimitiveFn)g_next[SLOT_DRAW_INDEXED_PRIMITIVE])(
        self, type, min_index, vertices, start_index, count);
}

static HRESULT WINAPI hook_draw_primitive_up(void *self, DWORD type, UINT count, const void *data,
                                             UINT stride)
{
    HRESULT result;
    if (recording(self)) {
        uint32_t bytes = vertices_for(type, count) * stride;
        if (data == NULL || bytes == 0) {
            g_overflow = 1; /* nothing sane to copy; do not replay this window */
        } else {
            uint32_t *p = emit(SLOT_DRAW_PRIMITIVE_UP, 4u + words_for(bytes));
            if (p != NULL) {
                p[0] = type;
                p[1] = count;
                p[2] = stride;
                p[3] = bytes;
                memcpy(&p[4], data, bytes);
            }
        }
        {
            uint32_t key[] = {SLOT_DRAW_PRIMITIVE_UP, type, count, stride, g_live.vs};
            key_draw(key, sizeof(key) / sizeof(key[0]));
        }
        rt_note_draw();
        ++g_draws;
    }
    result = ((DrawPrimitiveUpFn)g_next[SLOT_DRAW_PRIMITIVE_UP])(self, type, count, data, stride);
    if (tracking(self)) {
        /* D3D8: a UP draw leaves stream 0 unset. */
        g_live.stream[0] = NULL;
        g_live.stride[0] = 0;
        g_live.stream_known[0] = 1;
    }
    return result;
}

static HRESULT WINAPI hook_draw_indexed_primitive_up(void *self, DWORD type, UINT min_index,
                                                     UINT vertices, UINT count,
                                                     const void *index_data, DWORD index_format,
                                                     const void *vertex_data, UINT stride)
{
    HRESULT result;
    if (recording(self)) {
        uint32_t index_bytes =
            vertices_for(type, count) * (index_format == D3DFMT_INDEX16 ? 2u : 4u);
        uint32_t vertex_bytes = (min_index + vertices) * stride;
        if (index_data == NULL || vertex_data == NULL || index_bytes == 0 || vertex_bytes == 0) {
            g_overflow = 1;
        } else {
            uint32_t index_words = words_for(index_bytes);
            uint32_t *p = emit(SLOT_DRAW_INDEXED_PRIMITIVE_UP,
                               8u + index_words + words_for(vertex_bytes));
            if (p != NULL) {
                p[0] = type;
                p[1] = min_index;
                p[2] = vertices;
                p[3] = count;
                p[4] = index_format;
                p[5] = stride;
                p[6] = index_bytes;
                p[7] = vertex_bytes;
                memcpy(&p[8], index_data, index_bytes);
                memcpy(&p[8 + index_words], vertex_data, vertex_bytes);
            }
        }
        {
            uint32_t key[] = {SLOT_DRAW_INDEXED_PRIMITIVE_UP, type, min_index, vertices, count,
                              stride, g_live.vs};
            key_draw(key, sizeof(key) / sizeof(key[0]));
        }
        rt_note_draw();
        ++g_draws;
    }
    result = ((DrawIndexedPrimitiveUpFn)g_next[SLOT_DRAW_INDEXED_PRIMITIVE_UP])(
        self, type, min_index, vertices, count, index_data, index_format, vertex_data, stride);
    if (tracking(self)) {
        /* D3D8: an indexed UP draw leaves stream 0 and the indices unset. */
        g_live.stream[0] = NULL;
        g_live.stride[0] = 0;
        g_live.stream_known[0] = 1;
        g_live.ib = NULL;
        g_live.ib_base = 0;
        g_live.ib_known = 1;
    }
    return result;
}

static HRESULT WINAPI hook_set_vertex_shader(void *self, DWORD handle)
{
    HRESULT result;
    if (recording(self)) {
        uint32_t *p = emit(SLOT_SET_VERTEX_SHADER, 1);
        if (p != NULL) {
            p[0] = handle;
        }
    }
    result = ((SetHandleFn)g_next[SLOT_SET_VERTEX_SHADER])(self, handle);
    if (tracking(self) && SUCCEEDED(result)) {
        g_live.vs = handle;
        g_live.vs_known = 1;
    }
    return result;
}

static HRESULT WINAPI hook_set_pixel_shader(void *self, DWORD handle)
{
    HRESULT result;
    if (recording(self)) {
        uint32_t *p = emit(SLOT_SET_PIXEL_SHADER, 1);
        if (p != NULL) {
            p[0] = handle;
        }
    }
    result = ((SetHandleFn)g_next[SLOT_SET_PIXEL_SHADER])(self, handle);
    if (tracking(self) && SUCCEEDED(result)) {
        g_live.ps = handle;
        g_live.ps_known = 1;
    }
    return result;
}

/* Returns the recorded data, or NULL when there is none. */
static uint32_t *record_constants(uint32_t op, DWORD reg, const void *data, DWORD count)
{
    if (data == NULL || count == 0) {
        uint32_t *p = emit(op, 2);
        if (p != NULL) {
            p[0] = reg;
            p[1] = 0;
        }
        return NULL;
    }
    {
        uint32_t *p = emit(op, 2u + count * 4u);
        if (p != NULL) {
            p[0] = reg;
            p[1] = count;
            memcpy(&p[2], data, count * 16u);
            return &p[2];
        }
    }
    return NULL;
}

/* v1: remember each recorded constant block of the window, in the order
 * run_commands meets them. */
static void note_constants(const uint32_t *data, DWORD reg, DWORD count)
{
    if (data == NULL) {
        return;
    }
    if (g_const_count >= REPLAY_MAX_CONSTS) {
        g_const_overflow = 1;
        return;
    }
    g_consts[g_const_count].offset = (uint32_t)(data - g_words);
    g_consts[g_const_count].reg = reg;
    g_consts[g_const_count].count = count;
    g_consts[g_const_count].key = 0;
    ++g_const_count;
}

/* v1: give the constant blocks recorded since the last draw the key of this
 * draw (FNV-1a over the words that identify it). */
static void key_draw(const uint32_t *words, uint32_t n)
{
    uint32_t hash = 2166136261u;
    for (uint32_t i = 0; i < n; ++i) {
        hash = (hash ^ words[i]) * 16777619u;
    }
    for (uint32_t i = g_const_keyed; i < g_const_count; ++i) {
        g_consts[i].key = hash;
    }
    g_const_keyed = g_const_count;
}

static void shadow_constants(uint32_t (*values)[4], uint8_t *known, uint32_t capacity, DWORD reg,
                             const void *data, DWORD count)
{
    const uint32_t *source = (const uint32_t *)data;
    if (data == NULL) {
        return;
    }
    for (DWORD i = 0; i < count; ++i) {
        DWORD index = reg + i;
        if (index >= capacity) {
            break;
        }
        memcpy(values[index], &source[i * 4u], 16);
        known[index] = 1;
    }
}

static HRESULT WINAPI hook_set_vertex_shader_constant(void *self, DWORD reg, const void *data,
                                                      DWORD count)
{
    HRESULT result;
    if (recording(self)) {
        note_constants(record_constants(SLOT_SET_VERTEX_SHADER_CONSTANT, reg, data, count), reg,
                       count);
    }
    result = ((SetConstantFn)g_next[SLOT_SET_VERTEX_SHADER_CONSTANT])(self, reg, data, count);
    if (tracking(self) && SUCCEEDED(result)) {
        shadow_constants(g_live.vsc, g_live.vsc_known, VS_REGS, reg, data, count);
    }
    return result;
}

static HRESULT WINAPI hook_set_pixel_shader_constant(void *self, DWORD reg, const void *data,
                                                     DWORD count)
{
    HRESULT result;
    if (recording(self)) {
        record_constants(SLOT_SET_PIXEL_SHADER_CONSTANT, reg, data, count);
    }
    result = ((SetConstantFn)g_next[SLOT_SET_PIXEL_SHADER_CONSTANT])(self, reg, data, count);
    if (tracking(self) && SUCCEEDED(result)) {
        shadow_constants(g_live.psc, g_live.psc_known, PS_REGS, reg, data, count);
    }
    return result;
}

static HRESULT WINAPI hook_set_stream_source(void *self, UINT stream, void *buffer, UINT stride)
{
    HRESULT result;
    if (recording(self)) {
        uint32_t *p = emit(SLOT_SET_STREAM_SOURCE, 3);
        if (p != NULL) {
            p[0] = stream;
            p[1] = (uint32_t)(uintptr_t)buffer;
            p[2] = stride;
        }
        hold(buffer);
    }
    result = ((SetStreamSourceFn)g_next[SLOT_SET_STREAM_SOURCE])(self, stream, buffer, stride);
    if (tracking(self) && SUCCEEDED(result) && stream < STREAMS) {
        g_live.stream[stream] = buffer;
        g_live.stride[stream] = stride;
        g_live.stream_known[stream] = 1;
    }
    return result;
}

static HRESULT WINAPI hook_set_indices(void *self, void *buffer, UINT base_vertex)
{
    HRESULT result;
    if (recording(self)) {
        uint32_t *p = emit(SLOT_SET_INDICES, 2);
        if (p != NULL) {
            p[0] = (uint32_t)(uintptr_t)buffer;
            p[1] = base_vertex;
        }
        hold(buffer);
    }
    result = ((SetIndicesFn)g_next[SLOT_SET_INDICES])(self, buffer, base_vertex);
    if (tracking(self) && SUCCEEDED(result)) {
        g_live.ib = buffer;
        g_live.ib_base = base_vertex;
        g_live.ib_known = 1;
    }
    return result;
}

/* ---- Replay. */

static void *as_ptr(uint32_t value)
{
    return (void *)(uintptr_t)value;
}

/* Put the device back in the state it had when the window started, for every
 * value the shadow knows. Returns the number of calls made. */
static uint32_t restore_start_state(void *device, int vsc_dirty)
{
    const Shadow *s = &g_start;
    const Shadow *c = &g_live;
    uint32_t calls = 0;

    if (s->rt_known && (!c->rt_known || s->rt != c->rt || s->zs != c->zs)) {
        ((SetRenderTargetFn)g_orig[SLOT_SET_RENDER_TARGET])(device, s->rt, s->zs);
        ++calls;
    }
    for (uint32_t i = 0; i < RS_COUNT; ++i) {
        if (s->rs_known[i] && (!c->rs_known[i] || s->rs[i] != c->rs[i])) {
            ((SetRenderStateFn)g_orig[SLOT_SET_RENDER_STATE])(device, i, s->rs[i]);
            ++calls;
        }
    }
    for (uint32_t stage = 0; stage < TSS_STAGES; ++stage) {
        for (uint32_t type = 0; type < TSS_TYPES; ++type) {
            if (s->tss_known[stage][type] &&
                (!c->tss_known[stage][type] || s->tss[stage][type] != c->tss[stage][type])) {
                ((SetTextureStageStateFn)g_orig[SLOT_SET_TEXTURE_STAGE_STATE])(
                    device, stage, type, s->tss[stage][type]);
                ++calls;
            }
        }
    }
    for (uint32_t stage = 0; stage < TEX_STAGES; ++stage) {
        if (s->tex_known[stage] && (!c->tex_known[stage] || s->tex[stage] != c->tex[stage])) {
            ((SetTextureFn)g_orig[SLOT_SET_TEXTURE])(device, stage, s->tex[stage]);
            ++calls;
        }
    }
    for (uint32_t stream = 0; stream < STREAMS; ++stream) {
        if (s->stream_known[stream] &&
            (!c->stream_known[stream] || s->stream[stream] != c->stream[stream] ||
             s->stride[stream] != c->stride[stream])) {
            ((SetStreamSourceFn)g_orig[SLOT_SET_STREAM_SOURCE])(device, stream, s->stream[stream],
                                                                 s->stride[stream]);
            ++calls;
        }
    }
    if (s->ib_known && (!c->ib_known || s->ib != c->ib || s->ib_base != c->ib_base)) {
        ((SetIndicesFn)g_orig[SLOT_SET_INDICES])(device, s->ib, s->ib_base);
        ++calls;
    }
    if (s->vs_known && (!c->vs_known || s->vs != c->vs)) {
        ((SetHandleFn)g_orig[SLOT_SET_VERTEX_SHADER])(device, s->vs);
        ++calls;
    }
    if (s->ps_known && (!c->ps_known || s->ps != c->ps)) {
        ((SetHandleFn)g_orig[SLOT_SET_PIXEL_SHADER])(device, s->ps);
        ++calls;
    }
    for (uint32_t reg = 0; reg < VS_REGS; ++reg) {
        if (s->vsc_known[reg] &&
            (vsc_dirty || !c->vsc_known[reg] || memcmp(s->vsc[reg], c->vsc[reg], 16) != 0)) {
            ((SetConstantFn)g_orig[SLOT_SET_VERTEX_SHADER_CONSTANT])(device, reg, s->vsc[reg], 1);
            ++calls;
        }
    }
    for (uint32_t reg = 0; reg < PS_REGS; ++reg) {
        if (s->psc_known[reg] &&
            (!c->psc_known[reg] || memcmp(s->psc[reg], c->psc[reg], 16) != 0)) {
            ((SetConstantFn)g_orig[SLOT_SET_PIXEL_SHADER_CONSTANT])(device, reg, s->psc[reg], 1);
            ++calls;
        }
    }
    return calls;
}

/* v1: tick N-1 and N halfway, for constant block `index` of the window. */
static const void *blended_constants(uint32_t index)
{
    const ConstRef *c = &g_consts[index];
    const ConstRef *q = &g_prev[g_match[index]];
    const float *a = (const float *)&g_prev_pool[q->offset];
    const float *b = (const float *)&g_words[c->offset];
    for (uint32_t i = 0; i < c->count * 4u; ++i) {
        g_blend_tmp[i] = a[i] + (b[i] - a[i]) * 0.5f;
    }
    return g_blend_tmp;
}

/* `blend` = 1 replays the window with the planned constant blocks blended
 * (v1); 0 replays it exactly. */
static uint32_t run_commands(void *device, int blend)
{
    uint32_t position = 0;
    uint32_t failed = 0;
    uint32_t vs_index = 0;
    void *target = g_start.rt_known ? g_start.rt : NULL;

    while (position < g_used) {
        uint32_t header = g_words[position];
        uint32_t op = header & 0xFFu;
        uint32_t payload = header >> 8;
        const uint32_t *p = &g_words[position + 1u];
        HRESULT result = S_OK;

        if (op == SLOT_SET_RENDER_TARGET && p[0] != 0u) {
            target = as_ptr(p[0]);
        }
        if ((op == SLOT_CLEAR || op == SLOT_DRAW_PRIMITIVE || op == SLOT_DRAW_INDEXED_PRIMITIVE ||
             op == SLOT_DRAW_PRIMITIVE_UP || op == SLOT_DRAW_INDEXED_PRIMITIVE_UP) &&
            keep_target(target)) {
            ++g_kept_calls;
            ++g_kept_by_mode[g_keep_mode];
            position += 1u + payload;
            continue;
        }

        switch (op) {
        case SLOT_COPY_RECTS: {
            uint32_t rect_words = p[3] ? p[2] * 4u : 0u;
            const RECT *rects = p[3] ? (const RECT *)&p[COPY_RECTS_HEADER] : NULL;
            const POINT *points = p[4] ? (const POINT *)&p[COPY_RECTS_HEADER + rect_words] : NULL;
            result = ((CopyRectsFn)g_orig[op])(device, as_ptr(p[0]), rects, p[2], as_ptr(p[1]),
                                               points);
            if (FAILED(result)) {
                if (FAILED((HRESULT)p[5])) {
                    /* The game's own call failed the same way: nothing was
                     * copied live either, so the replay matches. */
                    ++g_copy_failed_as_live;
                    result = S_OK;
                } else {
                    log_copy_failure(p, rects, points, result, blend);
                }
            }
            break;
        }
        case SLOT_SET_RENDER_TARGET:
            result = ((SetRenderTargetFn)g_orig[op])(device, as_ptr(p[0]), as_ptr(p[1]));
            break;
        case SLOT_BEGIN_SCENE:
        case SLOT_END_SCENE:
            result = ((NoArgFn)g_orig[op])(device);
            break;
        case SLOT_CLEAR: {
            float z;
            memcpy(&z, &p[3], 4);
            result = ((ClearFn)g_orig[op])(device, p[0], p[5] ? (const void *)&p[6] : NULL, p[1],
                                           p[2], z, p[4]);
            break;
        }
        case SLOT_SET_TRANSFORM:
            result = ((SetTransformFn)g_orig[op])(device, p[0],
                                                  payload > 1u ? (const void *)&p[1] : NULL);
            break;
        case SLOT_SET_VIEWPORT:
            result = ((SetViewportFn)g_orig[op])(device, payload != 0u ? (const void *)p : NULL);
            break;
        case SLOT_SET_RENDER_STATE:
            result = ((SetRenderStateFn)g_orig[op])(device, p[0], p[1]);
            break;
        case SLOT_SET_TEXTURE:
            result = ((SetTextureFn)g_orig[op])(device, p[0], as_ptr(p[1]));
            break;
        case SLOT_SET_TEXTURE_STAGE_STATE:
            result = ((SetTextureStageStateFn)g_orig[op])(device, p[0], p[1], p[2]);
            break;
        case SLOT_DRAW_PRIMITIVE:
            result = ((DrawPrimitiveFn)g_orig[op])(device, p[0], p[1], p[2]);
            break;
        case SLOT_DRAW_INDEXED_PRIMITIVE:
            result = ((DrawIndexedPrimitiveFn)g_orig[op])(device, p[0], p[1], p[2], p[3], p[4]);
            break;
        case SLOT_DRAW_PRIMITIVE_UP:
            result = ((DrawPrimitiveUpFn)g_orig[op])(device, p[0], p[1], &p[4], p[2]);
            break;
        case SLOT_DRAW_INDEXED_PRIMITIVE_UP: {
            uint32_t index_words = words_for(p[6]);
            result = ((DrawIndexedPrimitiveUpFn)g_orig[op])(device, p[0], p[1], p[2], p[3], &p[8],
                                                            p[4], &p[8 + index_words], p[5]);
            break;
        }
        case SLOT_SET_VERTEX_SHADER:
        case SLOT_SET_PIXEL_SHADER:
            result = ((SetHandleFn)g_orig[op])(device, p[0]);
            break;
        case SLOT_SET_VERTEX_SHADER_CONSTANT:
        case SLOT_SET_PIXEL_SHADER_CONSTANT: {
            const void *data = p[1] != 0u ? (const void *)&p[2] : NULL;
            if (op == SLOT_SET_VERTEX_SHADER_CONSTANT && p[1] != 0u) {
                uint32_t index = vs_index++;
                if (blend && index < g_const_count && g_blend_block[index]) {
                    data = blended_constants(index);
                }
            }
            result = ((SetConstantFn)g_orig[op])(device, p[0], data, p[1]);
            break;
        }
        case SLOT_SET_STREAM_SOURCE:
            result = ((SetStreamSourceFn)g_orig[op])(device, p[0], as_ptr(p[1]), p[2]);
            break;
        case SLOT_SET_INDICES:
            result = ((SetIndicesFn)g_orig[op])(device, as_ptr(p[0]), p[1]);
            break;
        default:
            result = E_FAIL; /* not produced by any hook */
            break;
        }
        if (FAILED(result)) {
            ++failed;
            if (!g_failed_logged) {
                g_failed_logged = 1;
                log_line(0, "replay: first failed call: device slot %u (0x%08lX) in a%s replay at "
                            "game frame %u",
                         op, (unsigned long)result, blend ? " blended" : "n exact",
                         g_game_frames + 1u);
            }
        }
        position += 1u + payload;
    }
    return failed;
}

static unsigned long long qpc_now(void)
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (unsigned long long)now.QuadPart;
}

static uint32_t qpc_to_us(unsigned long long ticks)
{
    return g_qpf != 0 ? (uint32_t)((ticks * 1000000ULL) / g_qpf) : 0;
}

/* Sleep most of the way on a high-resolution timer, spin the last ~1.5 ms. */
static void wait_until(unsigned long long target)
{
    for (;;) {
        unsigned long long now = qpc_now();
        uint32_t remaining_us;
        if (now >= target) {
            return;
        }
        remaining_us = qpc_to_us(target - now);
        if (remaining_us > 2000u && g_timer != NULL && g_timer_high_resolution) {
            LARGE_INTEGER due;
            due.QuadPart = -(LONGLONG)(remaining_us - 1500u) * 10;
            if (SetWaitableTimer(g_timer, &due, 0, NULL, NULL, FALSE)) {
                WaitForSingleObject(g_timer, INFINITE);
                continue;
            }
        }
        YieldProcessor();
    }
}

/* Start a new window: drop the previous frame, remember the state it starts
 * from, and keep the resources that state refers to alive. */
static void begin_window(void)
{
    rt_end_window();
    release_refs();
    g_used = 0;
    g_overflow = 0;
    g_unsupported_slot = 0;
    g_reset_seen = 0;
    g_scenes = 0;
    g_scene_ends = 0;
    g_draws = 0;
    g_const_count = 0;
    g_const_keyed = 0;
    g_const_overflow = 0;
    g_start = g_live;
    g_rec_rt = g_live.rt_known ? g_live.rt : NULL;
    for (int i = 0; i < TEX_STAGES; ++i) {
        if (g_start.tex_known[i]) {
            hold(g_start.tex[i]);
        }
    }
    for (int i = 0; i < STREAMS; ++i) {
        if (g_start.stream_known[i]) {
            hold(g_start.stream[i]);
        }
    }
    if (g_start.ib_known) {
        hold(g_start.ib);
    }
    if (g_start.rt_known) {
        hold(g_start.rt);
        hold(g_start.zs);
    }
    g_window_valid = 1;
    g_present_calls = 0;
    g_in_present = 0;
}

/* Whether the recorded window can be replayed; -1 if it can, else a SKIP_*
 * reason. `period` receives the game period in QPC ticks. */
static int window_reason(HRESULT game_result, uint32_t *period)
{
    uint32_t value;
    if (!g_window_valid) {
        return SKIP_NOT_STARTED;
    }
    if (FAILED(game_result)) {
        return SKIP_PRESENT_FAILED;
    }
    if (g_reset_seen) {
        return SKIP_RESET;
    }
    if (g_unsupported_slot != 0) {
        return SKIP_UNSUPPORTED;
    }
    if (g_overflow) {
        return SKIP_OVERFLOW;
    }
    if (g_ref_overflow) {
        return SKIP_REFS;
    }
    if (g_scenes == 0 || g_scenes != g_scene_ends) {
        return SKIP_NO_SCENE;
    }
    value = *(const volatile uint32_t *)(uintptr_t)SH4_VA_PERIOD;
    /* 0 before the main loop starts; the stock tick is ~33 333 us. */
    if (value == 0 || qpc_to_us(value) < 20000u || qpc_to_us(value) > 50000u) {
        return SKIP_NO_PERIOD;
    }
    *period = value;
    return -1;
}

static int finite_value(float value)
{
    return fabsf(value) <= 3.0e38f; /* false for NaN and infinities */
}

/* A constant block jumps when one of its registers turns by more than
 * ~20 degrees (as a 3-vector) between the ticks, appears from or vanishes to
 * zero, or holds a non-finite value. Matrix rows of a camera cut do all of
 * these; continuous motion at 30 Hz does not. */
static int block_jumps(const ConstRef *c, const ConstRef *q)
{
    for (uint32_t r = 0; r < c->count; ++r) {
        const float *a = (const float *)&g_prev_pool[q->offset + r * 4u];
        const float *b = (const float *)&g_words[c->offset + r * 4u];
        float na;
        float nb;
        if (!finite_value(a[0]) || !finite_value(a[1]) || !finite_value(a[2]) ||
            !finite_value(a[3]) || !finite_value(b[0]) || !finite_value(b[1]) ||
            !finite_value(b[2]) || !finite_value(b[3])) {
            return 1;
        }
        na = a[0] * a[0] + a[1] * a[1] + a[2] * a[2];
        nb = b[0] * b[0] + b[1] * b[1] + b[2] * b[2];
        if ((na > 1e-8f) != (nb > 1e-8f)) {
            return 1;
        }
        if (na > 1e-8f) {
            float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
            if (dot < REPLAY_CUT_COS * sqrtf(na * nb)) {
                return 1;
            }
        }
    }
    return 0;
}

/* Match every constant block of this window with one of the previous window
 * (same draw key, register and size, in order, searching ahead so added or
 * removed draws do not break the rest) and decide which blocks blend.
 * Returns -1 to blend, else a BLEND_* reason. */
static int plan_blend(void)
{
    uint32_t next = 0;
    uint32_t matched = 0;
    uint32_t cut = 0;

    if (g_const_count == 0) {
        return BLEND_NOTHING;
    }
    for (uint32_t i = 0; i < g_const_count; ++i) {
        const ConstRef *c = &g_consts[i];
        uint32_t end = next + REPLAY_LOOKAHEAD;
        g_match[i] = -1;
        g_blend_block[i] = 0;
        if (c->count > VS_REGS) {
            continue;
        }
        if (end > g_prev_count) {
            end = g_prev_count;
        }
        for (uint32_t k = next; k < end; ++k) {
            const ConstRef *q = &g_prev[k];
            if (q->key == c->key && q->reg == c->reg && q->count == c->count) {
                g_match[i] = (int32_t)k;
                next = k + 1u;
                break;
            }
        }
        if (g_match[i] < 0) {
            continue;
        }
        ++matched;
        if (block_jumps(c, &g_prev[g_match[i]])) {
            ++cut;
        } else {
            g_blend_block[i] = 1;
        }
    }
    g_blocks_total += g_const_count;
    g_blocks_unmatched += g_const_count - matched;
    g_blocks_cut += cut;
    if (matched * 2u < g_const_count) {
        return BLEND_STRUCTURE;
    }
    if (cut * 5u > matched) {
        return BLEND_CUT;
    }
    g_blocks_blended += matched - cut;
    return -1;
}

static void count_blend_skip(int reason)
{
    ++g_blend_skips[reason];
    if (!g_blend_skip_logged[reason]) {
        g_blend_skip_logged[reason] = 1;
        log_line(0, "replay: first unblended frame: %s at game frame %u", kBlendNames[reason],
                 g_game_frames + 1u);
    }
}

/* v1: before the game's Present, redraw the window over the backbuffer with
 * the vertex-shader constants of ticks N-1 and N blended halfway, so the
 * game's Present shows the in-between image and the extra Present half a
 * period later shows tick N. Returns the alpha shown (0 = the live image). */
static float blend_before_present(void *device)
{
    int reason = -1;
    uint32_t period = 0;

    if (!g_blend_on) {
        reason = BLEND_OFF;
    } else if (window_reason(S_OK, &period) >= 0 || g_const_overflow) {
        reason = BLEND_UNREPLAYABLE;
    } else if (!g_prev_valid) {
        reason = BLEND_NO_PREVIOUS;
    } else if (g_cur_tick != g_prev_tick + 1u) {
        reason = BLEND_TICK;
    } else {
        reason = plan_blend();
    }
    if (reason >= 0) {
        count_blend_skip(reason);
        return 0.0f;
    }

    {
        unsigned long long start = qpc_now();
        uint32_t restored = restore_start_state(device, g_vsc_dirty);
        uint32_t failed = run_commands(device, 1);
        uint32_t us = qpc_to_us(qpc_now() - start);
        g_vsc_dirty = 1;
        g_failed_calls += failed;
        ++g_blends;
        g_blend_us_total += us;
        if (us > g_blend_us_max) {
            g_blend_us_max = us;
        }
        if (!g_logged_first_blend) {
            g_logged_first_blend = 1;
            log_line(0,
                     "replay: first blend at game frame %u: %u constant blocks, %u restored "
                     "calls, %u failed, %u us",
                     g_game_frames + 1u, g_const_count, restored, failed, us);
        }
    }
    return 0.5f;
}

/* F9 cycles the presentation mode for an in-place A/B:
 * blend -> replay only -> stock -> blend (without blend = 1: replay <-> stock). */
static void poll_mode_key(void)
{
    int down = sh4_hotkey_down(SH4_KEY_BLEND);
    if (down && !g_key_down) {
        const char *mode;
        if (g_replay_on && g_blend_configured && g_blend_on) {
            g_blend_on = 0;
            mode = "replay only (30 images, 60 presents)";
        } else if (g_replay_on) {
            g_replay_on = 0;
            mode = "stock (30 presents)";
        } else {
            g_replay_on = 1;
            g_blend_on = g_blend_configured;
            mode = g_blend_on ? "blend (60 images)" : "replay only (30 images, 60 presents)";
        }
        log_line(0, "replay: mode %s (F9) at game frame %u", mode, g_game_frames + 1u);
    }
    g_key_down = down;

    down = sh4_hotkey_down(SH4_KEY_REDRAW);
    if (down && !g_key8_down) {
        g_keep_mode = (g_keep_mode + 1) % KEEP_MODES;
        log_line(0, "replay: %s (F8 mode %d) at game frame %u", k_keep_names[g_keep_mode],
                 g_keep_mode, g_game_frames + 1u);
    }
    g_key8_down = down;
}

/* A square in the top-left corner names the F8 mode while it is not the
 * configured one, so an in-game A/B does not depend on counting key presses:
 * 0 white (none redrawn), 1 red (full-screen redrawn), 2 blue (small
 * redrawn), 3 yellow (all). */
static void draw_mode_marker(void *device)
{
    static const DWORD colours[KEEP_MODES] = {0xFFFFFFFFu, 0xFFFF0000u, 0xFF0040FFu, 0xFFFFFF00u};
    LONG rect[4] = {16, 16, 112, 112};
    if (g_keep_mode == g_keep_start || g_orig[SLOT_CLEAR] == NULL) {
        return;
    }
    ((ClearFn)g_orig[SLOT_CLEAR])(device, 1, rect, 0x1u /* D3DCLEAR_TARGET */,
                                  colours[g_keep_mode], 1.0f, 0);
}

float replay_before_present(void *device)
{
    float shown = 0.0f;
    if (!g_enabled || !g_installed) {
        return 0.0f;
    }
    g_saved_unsupported = g_unsupported_slot;
    g_present_calls = 0;
    g_cur_tick = *(const volatile uint32_t *)(uintptr_t)SH4_VA_TICK_COUNTER;
    poll_mode_key();
    if (g_blend_configured && g_replay_on && device == g_device) {
        shown = blend_before_present(device);
    }
    if (g_replay_on && device == g_device) {
        draw_mode_marker(device);
    }
    g_in_present = 1;
    return shown;
}

/* Put back every vertex-shader constant the game set, after a blended replay
 * that is not followed by an exact one. */
static void restore_live_constants(void *device)
{
    for (uint32_t reg = 0; reg < VS_REGS; ++reg) {
        if (g_live.vsc_known[reg]) {
            ((SetConstantFn)g_orig[SLOT_SET_VERTEX_SHADER_CONSTANT])(device, reg, g_live.vsc[reg],
                                                                     1);
        }
    }
}

/* v1: keep this window's constants as "tick N-1" for the next window. */
static void save_previous(int complete)
{
    uint32_t words = 0;
    g_prev_valid = 0;
    if (!g_blend_configured || !complete || g_const_overflow) {
        return;
    }
    for (uint32_t i = 0; i < g_const_count; ++i) {
        uint32_t need = g_consts[i].count * 4u;
        if (words + need > REPLAY_PREV_WORDS) {
            return;
        }
        memcpy(&g_prev_pool[words], &g_words[g_consts[i].offset], need * 4u);
        g_prev[i] = g_consts[i];
        g_prev[i].offset = words;
        words += need;
    }
    g_prev_count = g_const_count;
    g_prev_tick = g_cur_tick;
    g_prev_valid = 1;
}

static void count_skip(int reason, uint32_t detail)
{
    ++g_skips[reason];
    if (!g_skip_logged[reason]) {
        g_skip_logged[reason] = 1;
        if (reason == SKIP_UNSUPPORTED) {
            log_line(0, "replay: first skip: %s (device slot %u) at game frame %u",
                     kSkipNames[reason], detail, g_game_frames);
        } else {
            log_line(0, "replay: first skip: %s at game frame %u", kSkipNames[reason],
                     g_game_frames);
        }
    }
}

static void log_summary(const char *when)
{
    uint32_t skipped = 0;
    for (int i = 0; i < SKIP_COUNT; ++i) {
        skipped += g_skips[i];
    }
    log_line(0,
             "replay: %s: %u game frames, %u replayed, %u skipped; replay avg %.0f us max %u us; "
             "restored avg %.1f max %u calls; buffer max %u words; refs max %d; failed calls %u; "
             "late waits %u; calls during Present avg %.1f max %u",
             when, g_game_frames, g_replays, skipped,
             g_replays ? (double)g_replay_us_total / (double)g_replays : 0.0, g_replay_us_max,
             g_replays ? (double)g_restored_total / (double)g_replays : 0.0, g_restored_max,
             g_words_max, g_refs_max, g_failed_calls, g_late_waits,
             g_game_frames ? (double)g_present_calls_total / (double)g_game_frames : 0.0,
             g_present_calls_max);
    if (skipped != 0) {
        for (int i = 0; i < SKIP_COUNT; ++i) {
            if (g_skips[i] != 0) {
                log_line(0, "replay:   skipped %s: %u", kSkipNames[i], g_skips[i]);
            }
        }
    }
    if (strcmp(when, "closed") == 0 || (g_game_frames % (REPLAY_LOG_EVERY * 4u)) == 0u) {
        rt_log();
        log_line(0, "replay: offscreen draws and clears kept (not replayed): %llu; by F8 mode "
                    "%llu/%llu/%llu/%llu",
                 g_kept_calls, g_kept_by_mode[0], g_kept_by_mode[1], g_kept_by_mode[2],
                 g_kept_by_mode[3]);
    }
    if (g_live_copy_failed != 0 || g_copy_failed_as_live != 0 || g_copy_failed_only != 0) {
        log_line(0, "replay: CopyRects: %u live failures, %u replayed failures matching a live "
                    "one, %u replay-only failures",
                 g_live_copy_failed, g_copy_failed_as_live, g_copy_failed_only);
    }
    if (g_blend_configured) {
        double blocks = g_blocks_total ? (double)g_blocks_total : 1.0;
        log_line(0,
                 "replay: blend %s: %u blended frames; blend avg %.0f us max %u us; constant "
                 "blocks %llu: %.1f%% blended, %.1f%% unmatched, %.1f%% jumped",
                 when, g_blends,
                 g_blends ? (double)g_blend_us_total / (double)g_blends : 0.0, g_blend_us_max,
                 g_blocks_total, 100.0 * (double)g_blocks_blended / blocks,
                 100.0 * (double)g_blocks_unmatched / blocks,
                 100.0 * (double)g_blocks_cut / blocks);
        for (int i = 0; i < BLEND_COUNT; ++i) {
            if (g_blend_skips[i] != 0) {
                log_line(0, "replay:   unblended %s: %u", kBlendNames[i], g_blend_skips[i]);
            }
        }
    }
}

int replay_after_present(void *device, HRESULT game_result, unsigned long long present_start,
                         Sh4PresentFn present, ReplayPresent *out)
{
    int reason = -1;
    uint32_t detail = 0;
    uint32_t period = 0;
    int presented = 0;

    if (!g_enabled || !g_installed || device != g_device || present == NULL) {
        g_in_present = 0;
        return 0;
    }
    /* Unsupported calls made by the layers below during Present do not belong
     * to the game's frame. g_in_present stays set through the replay and the
     * extra Present; begin_window clears it. */
    g_unsupported_slot = g_saved_unsupported;
    g_present_calls_total += g_present_calls;
    if (g_present_calls > g_present_calls_max) {
        g_present_calls_max = g_present_calls;
    }
    if (g_present_calls != 0 && !g_logged_present_calls) {
        g_logged_present_calls = 1;
        log_line(0, "replay: %u device calls arrived during the game's Present (frame %u); "
                    "forwarded, not recorded", g_present_calls, g_game_frames + 1u);
    }
    ++g_game_frames;
    if (g_used > g_words_max) {
        g_words_max = g_used;
    }
    if (g_ref_count > g_refs_max) {
        g_refs_max = g_ref_count;
    }

    reason = window_reason(game_result, &period);
    if (reason < 0 && !g_replay_on) {
        reason = SKIP_OFF;
    }
    if (reason >= 0 && g_vsc_dirty) {
        /* A blended replay ran, but no exact one follows. */
        restore_live_constants(device);
        g_vsc_dirty = 0;
    }
    if (g_unsupported_slot != 0) {
        /* The call may have changed state the shadow does not track. */
        detail = g_unsupported_slot - 1u;
        forget_state(device);
    }

    if (reason < 0) {
        unsigned long long replay_start = qpc_now();
        uint32_t restored = restore_start_state(device, g_vsc_dirty);
        uint32_t failed = run_commands(device, 0);
        unsigned long long replay_end;
        draw_mode_marker(device);
        replay_end = qpc_now();
        unsigned long long target = present_start + period / 2u;
        g_vsc_dirty = 0;
        uint32_t replay_us = qpc_to_us(replay_end - replay_start);

        g_failed_calls += failed;
        g_restored_total += restored;
        if (restored > g_restored_max) {
            g_restored_max = restored;
        }
        if (replay_end > present_start + period) {
            reason = SKIP_LATE;
        } else {
            if (replay_end > target) {
                ++g_late_waits; /* present at once; the replay itself overran half a period */
            } else {
                wait_until(target);
            }
            out->before = qpc_now();
            present(device, NULL, NULL, NULL, NULL);
            out->after = qpc_now();
            out->replay_us = replay_us;
            presented = 1;
            ++g_replays;
            g_replay_us_total += replay_us;
            if (replay_us > g_replay_us_max) {
                g_replay_us_max = replay_us;
            }
            if (!g_logged_first) {
                g_logged_first = 1;
                log_line(0,
                         "replay: first replay at game frame %u: %u words, %u draws, %u restored "
                         "calls, %u failed, %u us",
                         g_game_frames, g_used, g_draws, restored, failed, replay_us);
            }
        }
    }
    if (reason >= 0) {
        count_skip(reason, detail);
    }
    if ((g_game_frames % REPLAY_LOG_EVERY) == 0u) {
        log_summary("so far");
    }

    save_previous(reason < 0 || reason == SKIP_LATE);
    begin_window();
    return presented;
}

void replay_configure(const Sh4Config *config)
{
    LARGE_INTEGER frequency;

    g_enabled = 0;
    g_blend_configured = 0;
    if (config != NULL && config->interp_blend == 1 && config->interp_replay != 1) {
        log_warn("replay: interp.blend=1 needs interp.replay=1; blend disabled");
    }
    if (config == NULL || config->interp_replay != 1) {
        return;
    }
    if (!config->core_enabled) {
        log_warn("replay: interp.replay=1 needs core.enabled=1; disabled");
        return;
    }
    if (config->present_fps != 30) {
        log_warn("replay: interp.replay=1 needs present_fps=30 (the game keeps its stock tick); "
                 "disabled");
        return;
    }
    if (config->interp_camera != 0) {
        log_warn("replay: interp.replay=1 cannot run with interp.camera=%d (the 60/30 split); "
                 "disabled", config->interp_camera);
        return;
    }

    QueryPerformanceFrequency(&frequency);
    g_qpf = (unsigned long long)frequency.QuadPart;
    g_timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                     TIMER_ALL_ACCESS);
    g_timer_high_resolution = g_timer != NULL;
    if (g_timer == NULL) {
        log_warn("replay: no high-resolution timer (error %lu); the half-period wait spins",
                 GetLastError());
    }
    g_enabled = 1;
    g_keep_mode = config->interp_redraw_targets >= 0 && config->interp_redraw_targets < KEEP_MODES
                      ? config->interp_redraw_targets
                      : KEEP_FULL;
    g_keep_start = g_keep_mode;
    log_line(0, "replay: %s (interp.redraw_targets=%d; F8 cycles 0-3)",
             k_keep_names[g_keep_mode], g_keep_mode);
    if (config->interp_blend == 1) {
        g_blend_configured = 1;
        g_blend_on = 1;
        log_line(0, "replay: v1 blend enabled: the game's Present shows ticks N-1 and N blended "
                    "halfway (vertex-shader constants), the extra Present half a period later "
                    "shows tick N; F9 toggles the blend");
    } else {
        log_line(0, "replay: v0 enabled: every game frame is replayed and presented again half a "
                    "period later (60 presents, 30 images)");
    }
}

int replay_enabled(void)
{
    return g_enabled;
}

void replay_install(void *device, void **device_vtable, void *const *original)
{
    static const struct {
        int slot;
        void *hook;
    } kRecorders[] = {
        {SLOT_RESET, (void *)hook_reset},
        {SLOT_COPY_RECTS, (void *)hook_copy_rects},
        {SLOT_SET_RENDER_TARGET, (void *)hook_set_render_target},
        {SLOT_BEGIN_SCENE, (void *)hook_begin_scene},
        {SLOT_END_SCENE, (void *)hook_end_scene},
        {SLOT_CLEAR, (void *)hook_clear},
        {SLOT_SET_TRANSFORM, (void *)hook_set_transform},
        {SLOT_SET_VIEWPORT, (void *)hook_set_viewport},
        {SLOT_SET_RENDER_STATE, (void *)hook_set_render_state},
        {SLOT_SET_TEXTURE, (void *)hook_set_texture},
        {SLOT_SET_TEXTURE_STAGE_STATE, (void *)hook_set_texture_stage_state},
        {SLOT_DRAW_PRIMITIVE, (void *)hook_draw_primitive},
        {SLOT_DRAW_INDEXED_PRIMITIVE, (void *)hook_draw_indexed_primitive},
        {SLOT_DRAW_PRIMITIVE_UP, (void *)hook_draw_primitive_up},
        {SLOT_DRAW_INDEXED_PRIMITIVE_UP, (void *)hook_draw_indexed_primitive_up},
        {SLOT_SET_VERTEX_SHADER, (void *)hook_set_vertex_shader},
        {SLOT_SET_VERTEX_SHADER_CONSTANT, (void *)hook_set_vertex_shader_constant},
        {SLOT_SET_STREAM_SOURCE, (void *)hook_set_stream_source},
        {SLOT_SET_INDICES, (void *)hook_set_indices},
        {SLOT_SET_PIXEL_SHADER, (void *)hook_set_pixel_shader},
        {SLOT_SET_PIXEL_SHADER_CONSTANT, (void *)hook_set_pixel_shader_constant},
        {39, (void *)replay_unsupported_39},
        {42, (void *)replay_unsupported_42},
        {44, (void *)replay_unsupported_44},
        {46, (void *)replay_unsupported_46},
        {48, (void *)replay_unsupported_48},
        {52, (void *)replay_unsupported_52},
        {53, (void *)replay_unsupported_53},
        {54, (void *)replay_unsupported_54},
        {55, (void *)replay_unsupported_55},
        {57, (void *)replay_unsupported_57},
        {58, (void *)replay_unsupported_58},
        {66, (void *)replay_unsupported_66},
        {68, (void *)replay_unsupported_68},
        {74, (void *)replay_unsupported_74},
        {78, (void *)replay_unsupported_78},
        {90, (void *)replay_unsupported_90},
        {94, (void *)replay_unsupported_94},
        {95, (void *)replay_unsupported_95},
        {96, (void *)replay_unsupported_96},
    };

    if (!g_enabled || g_installed || device == NULL || device_vtable == NULL || original == NULL) {
        return;
    }
    for (size_t i = 0; i < ARRAYSIZE(kRecorders); ++i) {
        if (original[kRecorders[i].slot] == NULL) {
            log_warn("replay: device slot %d is empty; replay disabled", kRecorders[i].slot);
            g_enabled = 0;
            return;
        }
    }
    memcpy(g_orig, original, sizeof(g_orig));
    memcpy(g_next, device_vtable, sizeof(g_next));
    for (size_t i = 0; i < ARRAYSIZE(kRecorders); ++i) {
        device_vtable[kRecorders[i].slot] = kRecorders[i].hook;
    }
    g_device = device;
    forget_state(device);
    g_window_valid = 0; /* calls before the first Present are graphics init */
    g_installed = 1;
    log_line(0, "replay: %u device slots hooked (%u record or track state, %u mark a frame "
                "unreplayable)",
             (unsigned)ARRAYSIZE(kRecorders), 21u, (unsigned)ARRAYSIZE(kRecorders) - 21u);
}

void replay_shutdown(void)
{
    if (!g_enabled) {
        return;
    }
    if (g_installed) {
        log_summary("closed");
    }
    /* The process may be terminating: do not call into other modules. The
     * at most one window of held references is left to the OS. */
    g_ref_count = 0;
    if (g_timer != NULL) {
        CloseHandle(g_timer);
        g_timer = NULL;
    }
    g_enabled = 0;
    g_installed = 0;
}
