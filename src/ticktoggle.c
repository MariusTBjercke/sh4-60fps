#include "ticktoggle.h"

#include "ini.h"
#include "log.h"
#include "osd.h"
#include "patch.h"

#include <string.h>
#include <windows.h>

/* Live state the sites only set at start-up (docs/re/TIME-BASE.md, TICK-RATE.md). */
#define VA_PERIOD 0x00610DDCu      /* u32 QPC ticks per tick; read by the loop at 0x41521C */
#define VA_QPF 0x013DC398u         /* u64 QueryPerformanceFrequency */
#define VA_QPC_OK 0x00ECB328u      /* 1 when the loop uses QPC */
#define VA_FPS 0x005D5248u         /* fps global; dt = 1 / fps */
#define VA_FRAME 0x013DC324u       /* tick counter */
#define VA_ANIM_FPS 0x00ED57D4u    /* sgAnimeSetTimeBase (0x417DF0): fps as float */
#define VA_ANIM_INV 0x00ED57D8u    /* 1 / fps */
#define VA_ANIM_STEP 0x00ED57DCu   /* (int)(7680 / fps): 256 at 30, 128 at 60 */
#define VA_SLOTS 0x011B6020u       /* entity slots, stride 0x430 (0x553850 walks 300) */
#define SLOT_STRIDE 0x430u
#define SLOT_COUNT 300
#define SLOT_DRAW 0x408u           /* draw object; +0x30 its model (0x45CC10) */
#define SLOT_MODEL 0x40Cu          /* model when the kind is not 1..0x12 */
#define SLOT_KIND 0x414u           /* short */
#define MODEL_WORK 0xE0u           /* clip work (0x55C3B0) */
#define VA_PLAYER 0x00FD5BA0u      /* player struct pointer (0x010A0F20), not in the slot table */
#define PLAYER_MODEL 0x1B0u        /* model whose foot nodes 0x535760 tests */
#define PLAYER_WORK 0x1B8u         /* clip work 0x52E980 sets the rate on */
#define PLAYER_STATE 0x3B8u        /* index into the rate table 0x694C0C */
#define PLAYER_RAMP 0x3D4u         /* footstep slow-down divisor (0x52E980) */
#define PLAYER_HEADING 0x84u       /* yaw in radians; the movers add p[2] * step per tick */
#define PLAYER_ACT 0x214u          /* action state (3 = action wind-up, 0x53CB50) */
#define PLAYER_ITEM_KIND 0x244u    /* item kind the pickup/examine windows key on (0x5448C0) */
#define VA_MSG_STAMP 0x010A5020u   /* interaction tick stamp (0x544170) */
#define VA_MSG_SNAP 0x010A5024u    /* stamp snapshot taken by 0x544470/0x5448C0 */
#define VA_MSG_FLAG 0x010A4FC4u    /* set by the prompt code; 0x544170 advances the stamp only when 0 */
#define VA_PICKUP_SUB 0x010A1134u  /* pickup/examine sub-state (0x53D930) */
#define SLOT_CALLBACK 0x404u       /* per-tick callback; 0x553850 calls it with the slot */
#define PLAYER_CALLBACK 0x00534AE0u /* the player's per-tick visual update */
#define VA_FOOT_LEFT 0x010A1D60u   /* footstep edge latches (0x535760) */
#define VA_FOOT_RIGHT 0x010A1D61u
#define VA_EYE_Y 0x00FD5AF4u       /* camera matrix 0xFD5AC0 translation y */
#define WORK_PLAYHEAD 0x34u        /* sgAnimeStep 0x4192A0: playhead += step */
#define WORK_STEP 0x38u
#define PROBE_MS 1000u
/* Game state stack (0x555C20 push, 0x555C40 read, 0x555C50 set): the level-0
 * entry is the top-level state the tick dispatcher 0x42D1A0 runs from the
 * table 0x611964. 3 = title (0x42CE40), 4 = load/save menu (0x42CF10 ->
 * 0x571B40), 5 = options (0x42CFF0 -> 0x526BE0), 6 = in game (0x42D0E0). */
#define VA_STATE0 0x01236D4Cu
/* In-game menu state (state 6 only; 0x4F9110, called every tick from the
 * in-game dispatch 0x4EF980). 0 = playing; a request (0x4F8BA0 for buttons,
 * 0x4F8DD0 for a script) sets -1 and the target in 0x0107BF58, which
 * 0x4F9110 copies on the next tick. 1 = script-driven (callback 0x0107BF5C),
 * 2 = pause menu (0x4F8E90), 3 = memo/map (0x51E7B0, mode 0x0107BF6C),
 * 5 = items (0x50F380), 6 = options (0x526BE0(1)), 8 = closing (one tick,
 * then 0), 9 = quit to title. 0x4F8DB0 is the game's own "menu open" test
 * (> 0). */
#define VA_INGAME_MENU 0x0107BF54u
/* The requested menu. 0x4F9110 turns -1 into 0 one tick before it copies the
 * request (-1 -> 0 -> target, seen on the save diary), so a pending request
 * counts as a menu too; the copy clears it. */
#define VA_INGAME_REQUEST 0x0107BF58u

static const Sh4Site *g_sites;
static int g_count;
static HANDLE g_thread;
static volatile LONG g_stop;
static int g_fast = 1;
static unsigned g_switches;
static int g_user_fast = 1;  /* the F7 choice */
static int g_menus;          /* [tick] menus */
static int g_in_menu;        /* a menu state is active (only with g_menus) */
static unsigned g_menu_switches;
/* [tick] scene_lock: the cutscene motion player 0x560860 adds its step to the
 * frame float at 0x01076CE0 + 0xE0 every tick while a scene plays and leaves
 * it alone otherwise. A scene counts as running while that frame moved in
 * the last SCENE_QUIET ticks (ticks with a menu open are not counted, so a
 * paused scene stays running). The rate key is ignored until it has ended
 * (docs/validation/10-scene-lock-2026-12-01.md). */
#define VA_SCENE_FRAME 0x01076DC0u
#define VA_TICK 0x013DC324u
#define SCENE_QUIET 30u
static int g_scene_lock;
static int g_in_scene;

/* Once a second: how far each entity's main clip playhead moved, in clip
 * seconds (7680 units = 1 s of clip at any timebase). Equal at 30 and 60 Hz
 * means the clip runs at wall-clock speed. Diagnostic for the owner's "head
 * bob and footsteps faster at 60" report (0.9.1 run). The work is found as
 * the actor controller 0x44ECD0 finds it (0x45CC10 -> 0x55C3B0). */
static uint32_t g_probe_work[SLOT_COUNT];
static int32_t g_probe_head[SLOT_COUNT];
static uint32_t g_probe_frame;
static DWORD g_probe_ms;
static int g_probe_have;
static unsigned g_probe_quiet;

static uint32_t slot_work(uint32_t slot)
{
    __try {
        int16_t kind = *(volatile int16_t *)(uintptr_t)(slot + SLOT_KIND);
        uint32_t model;
        if (kind > 0 && kind < 0x13) {
            uint32_t draw = *(volatile uint32_t *)(uintptr_t)(slot + SLOT_DRAW);
            if (draw == 0) {
                return 0;
            }
            model = *(volatile uint32_t *)(uintptr_t)(draw + 0x30);
        } else {
            model = *(volatile uint32_t *)(uintptr_t)(slot + SLOT_MODEL);
        }
        if (model < 0x10000u) {
            return 0;
        }
        return *(volatile uint32_t *)(uintptr_t)(model + MODEL_WORK);
    } __except (1) {
        return 0;
    }
}

static int read_work(uint32_t work, int32_t *head, int32_t *step)
{
    if (work < 0x10000u) {
        return 0;
    }
    __try {
        *head = *(volatile int32_t *)(uintptr_t)(work + WORK_PLAYHEAD);
        *step = *(volatile int32_t *)(uintptr_t)(work + WORK_STEP);
        return 1;
    } __except (1) {
        return 0;
    }
}

/* First-person cadence, sampled every ~2 ms: footstep latch rising edges
 * (one per foot event, the trigger of SE 0x9C4B) and the camera eye height
 * (peaks of 0xFD5AF4 with a small hysteresis = head-bob cycles). */
static unsigned g_fp_steps;
static uint8_t g_fp_left;
static uint8_t g_fp_right;
static unsigned g_fp_peaks;
static float g_fp_last_y;
static float g_fp_extreme;
static int g_fp_rising;
static float g_fp_min = 1e30f;
static float g_fp_max = -1e30f;
static int g_fp_have_y;

static void sample_fp(void)
{
    __try {
        uint8_t left = *(volatile uint8_t *)(uintptr_t)VA_FOOT_LEFT;
        uint8_t right = *(volatile uint8_t *)(uintptr_t)VA_FOOT_RIGHT;
        float y = *(volatile float *)(uintptr_t)VA_EYE_Y;
        if (left && !g_fp_left) {
            ++g_fp_steps;
        }
        if (right && !g_fp_right) {
            ++g_fp_steps;
        }
        g_fp_left = left;
        g_fp_right = right;
        if (y == y && y > -1e6f && y < 1e6f) {
            if (y < g_fp_min) {
                g_fp_min = y;
            }
            if (y > g_fp_max) {
                g_fp_max = y;
            }
            if (!g_fp_have_y) {
                g_fp_have_y = 1;
                g_fp_extreme = y;
            } else if (g_fp_rising) {
                if (y > g_fp_extreme) {
                    g_fp_extreme = y;
                } else if (g_fp_extreme - y > 0.25f) {
                    ++g_fp_peaks; /* a maximum followed by a drop */
                    g_fp_rising = 0;
                    g_fp_extreme = y;
                }
            } else {
                if (y < g_fp_extreme) {
                    g_fp_extreme = y;
                } else if (y - g_fp_extreme > 0.25f) {
                    g_fp_rising = 1;
                    g_fp_extreme = y;
                }
            }
            g_fp_last_y = y;
        }
    } __except (1) {
    }
}

/* The player entity: the slot whose callback is 0x534AE0. Its model is at
 * slot+0x1B0 (0x535760), the clip works at +0x1B4/+0x1B8 (0x52E3C0, 0x52E7A0). */
static void describe_work(char *out, uint32_t work, uint32_t *last_work, int32_t *last_head,
                          double seconds)
{
    int32_t head = 0;
    int32_t step = 0;
    if (!read_work(work, &head, &step)) {
        wsprintfA(out, "%08X -", work);
        *last_work = 0;
        return;
    }
    if (work == *last_work) {
        double rate = (double)(int32_t)(head - *last_head) / 7680.0 / seconds;
        int milli = (int)(rate * 1000.0 + (rate < 0 ? -0.5 : 0.5));
        wsprintfA(out, "%08X %d.%03d/%d", work, milli / 1000, (milli < 0 ? -milli : milli) % 1000,
                  step);
    } else {
        wsprintfA(out, "%08X new/%d", work, step);
    }
    *last_work = work;
    *last_head = head;
}

static uint32_t g_ps_work[3];
static int32_t g_ps_head[3];

static void probe_fp(double seconds, int report)
{
    int slot_index = -1;
    uint32_t works[3] = {0, 0, 0};
    char part[3][64];
    for (int i = 0; i < SLOT_COUNT; ++i) {
        uint32_t slot = VA_SLOTS + (uint32_t)i * SLOT_STRIDE;
        __try {
            if (*(volatile uint32_t *)(uintptr_t)(slot + SLOT_CALLBACK) == PLAYER_CALLBACK) {
                uint32_t model = *(volatile uint32_t *)(uintptr_t)(slot + PLAYER_MODEL);
                slot_index = i;
                works[0] = *(volatile uint32_t *)(uintptr_t)(slot + 0x1B4u);
                works[1] = *(volatile uint32_t *)(uintptr_t)(slot + PLAYER_WORK);
                works[2] = model >= 0x10000u
                               ? *(volatile uint32_t *)(uintptr_t)(model + MODEL_WORK)
                               : 0;
                break;
            }
        } __except (1) {
        }
    }
    for (int k = 0; k < 3; ++k) {
        describe_work(part[k], works[k], &g_ps_work[k], &g_ps_head[k], seconds);
    }
    if (report) {
        int range_milli = g_fp_max >= g_fp_min ? (int)((g_fp_max - g_fp_min) * 1000.0f) : 0;
        log_line(0, "fp: %s steps %u, eye-y peaks %u, eye-y range %d.%03d; player slot %d "
                    "works +1B4 %s, +1B8 %s, model %s (clip-s per s/step)",
                 g_fast ? "60 Hz" : "30 Hz", g_fp_steps, g_fp_peaks, range_milli / 1000,
                 range_milli % 1000, slot_index, part[0], part[1], part[2]);
    }
    g_fp_steps = 0;
    g_fp_peaks = 0;
    g_fp_min = 1e30f;
    g_fp_max = -1e30f;
}

/* The player's two candidate clips, read straight from the player struct. */
static uint32_t g_pp_work[2];
static int32_t g_pp_head[2];

/* Turn speed: the 2 ms loop sums |heading change| (wrapped to +-pi) so the
 * once-a-second player line can report rad/s (Q17, [tick] turn). */
static float g_turn_last;
static int g_turn_have;
static double g_turn_sum;

static void sample_turn(void)
{
    __try {
        uint32_t player = *(volatile uint32_t *)(uintptr_t)VA_PLAYER;
        float h;
        if (player < 0x10000u) {
            g_turn_have = 0;
            return;
        }
        h = *(volatile float *)(uintptr_t)(player + PLAYER_HEADING);
        if (!(h == h) || h > 1e4f || h < -1e4f) {
            return;
        }
        if (g_turn_have) {
            double d = (double)h - (double)g_turn_last;
            while (d > 3.14159265358979) {
                d -= 6.28318530717959;
            }
            while (d < -3.14159265358979) {
                d += 6.28318530717959;
            }
            g_turn_sum += d < 0 ? -d : d;
        }
        g_turn_last = h;
        g_turn_have = 1;
    } __except (1) {
        g_turn_have = 0;
    }
}

/* Pickup/examine trace (owner report 0.9.14): log every change of the
 * player's clip index, action state, pickup sub-state or message snapshot,
 * with the tick and the clip frame, so a 60 Hz and a 30 Hz pickup can be
 * compared step by step. */
static int32_t g_pk_state = -1;
static int32_t g_pk_act = -1;
static int32_t g_pk_sub = -1;
static uint32_t g_pk_snap;
static uint32_t g_pk_flag;
static unsigned g_pk_lines;

static void sample_pickup(void)
{
    int32_t state, act, sub, head = 0, frames = 0;
    uint32_t snap, flag, stamp, work, frame;
    __try {
        uint32_t player = *(volatile uint32_t *)(uintptr_t)VA_PLAYER;
        if (player < 0x10000u) {
            return;
        }
        state = *(volatile int32_t *)(uintptr_t)(player + PLAYER_STATE);
        act = *(volatile int32_t *)(uintptr_t)(player + PLAYER_ACT);
        sub = *(volatile int32_t *)(uintptr_t)VA_PICKUP_SUB;
        snap = *(volatile uint32_t *)(uintptr_t)VA_MSG_SNAP;
        flag = *(volatile uint32_t *)(uintptr_t)VA_MSG_FLAG;
        stamp = *(volatile uint32_t *)(uintptr_t)VA_MSG_STAMP;
        frame = *(volatile uint32_t *)(uintptr_t)VA_FRAME;
        work = *(volatile uint32_t *)(uintptr_t)(player + PLAYER_WORK);
        if (work >= 0x10000u) {
            uint32_t clip = *(volatile uint32_t *)(uintptr_t)work;
            head = *(volatile int32_t *)(uintptr_t)(work + WORK_PLAYHEAD);
            frames = clip >= 0x10000u ? *(volatile int16_t *)(uintptr_t)(clip + 4) : 0;
        }
    } __except (1) {
        return;
    }
    if (state == g_pk_state && act == g_pk_act && sub == g_pk_sub && snap == g_pk_snap &&
        (flag != 0) == (g_pk_flag != 0)) {
        return;
    }
    if (g_pk_lines < 4000u) {
        int x10 = (int)(((long long)head * 10) / 256);
        ++g_pk_lines;
        log_line(0, "pick: %s tick %u clip %d act %d sub %d frame %d.%d/%d stamp %u snap %u flag %u",
                 g_fast ? "60 Hz" : "30 Hz", frame, state, act, sub, x10 / 10,
                 (x10 < 0 ? -x10 : x10) % 10, frames, stamp, snap, flag);
    }
    g_pk_state = state;
    g_pk_act = act;
    g_pk_sub = sub;
    g_pk_snap = snap;
    g_pk_flag = flag;
}

static void probe_player(double seconds, int report)
{
    uint32_t player = 0;
    uint32_t works[2] = {0, 0};
    int32_t state = 0;
    float ramp = 0.0f;
    int32_t act = 0;
    int32_t kind = 0;
    uint32_t stamp = 0;
    uint32_t snap = 0;
    uint32_t flag = 0;
    int32_t sub = 0;
    int32_t frame_x10 = -1;
    int32_t frames = 0;
    char part[2][96];
    __try {
        uint32_t model;
        player = *(volatile uint32_t *)(uintptr_t)VA_PLAYER;
        if (player < 0x10000u) {
            return;
        }
        works[0] = *(volatile uint32_t *)(uintptr_t)(player + PLAYER_WORK);
        model = *(volatile uint32_t *)(uintptr_t)(player + PLAYER_MODEL);
        works[1] = model >= 0x10000u ? *(volatile uint32_t *)(uintptr_t)(model + MODEL_WORK) : 0;
        state = *(volatile int32_t *)(uintptr_t)(player + PLAYER_STATE);
        ramp = *(volatile float *)(uintptr_t)(player + PLAYER_RAMP);
        act = *(volatile int32_t *)(uintptr_t)(player + PLAYER_ACT);
        kind = *(volatile int32_t *)(uintptr_t)(player + PLAYER_ITEM_KIND);
        stamp = *(volatile uint32_t *)(uintptr_t)VA_MSG_STAMP;
        snap = *(volatile uint32_t *)(uintptr_t)VA_MSG_SNAP;
        flag = *(volatile uint32_t *)(uintptr_t)VA_MSG_FLAG;
        sub = *(volatile int32_t *)(uintptr_t)VA_PICKUP_SUB;
        if (works[0] >= 0x10000u) {
            /* 0x417FD0: clip frame = playhead / 256, header +4 = frame count */
            uint32_t clip = *(volatile uint32_t *)(uintptr_t)works[0];
            int32_t head = *(volatile int32_t *)(uintptr_t)(works[0] + WORK_PLAYHEAD);
            frame_x10 = (int32_t)(((long long)head * 10) / 256);
            frames = clip >= 0x10000u ? *(volatile int16_t *)(uintptr_t)(clip + 4) : 0;
        }
    } __except (1) {
        return;
    }
    for (int k = 0; k < 2; ++k) {
        int32_t head = 0;
        int32_t step = 0;
        part[k][0] = '\0';
        if (!read_work(works[k], &head, &step)) {
            wsprintfA(part[k], "%08X -", works[k]);
            g_pp_work[k] = 0;
            continue;
        }
        if (works[k] == g_pp_work[k]) {
            double rate = (double)(int32_t)(head - g_pp_head[k]) / 7680.0 / seconds;
            int milli = (int)(rate * 1000.0 + (rate < 0 ? -0.5 : 0.5));
            wsprintfA(part[k], "%08X %d.%03d clip-s/s step %d", works[k], milli / 1000,
                      (milli < 0 ? -milli : milli) % 1000, step);
        } else {
            wsprintfA(part[k], "%08X new, step %d", works[k], step);
        }
        g_pp_work[k] = works[k];
        g_pp_head[k] = head;
    }
    if (report) {
        log_line(0, "player: %s struct %08X state %d act %d sub %d kind %d frame %d.%d/%d msg stamp %u "
                    "snap %u flag %u ramp %.2f turn %.2f rad/s; work+1B8 %s; model work %s",
                 g_fast ? "60 Hz" : "30 Hz", player, state, act, sub, kind, frame_x10 / 10,
                 (frame_x10 < 0 ? -frame_x10 : frame_x10) % 10, frames, stamp, snap, flag,
                 (double)ramp, seconds > 0.0 ? g_turn_sum / seconds : 0.0, part[0], part[1]);
    }
    g_turn_sum = 0.0;
}

static void probe_anim(void)
{
    DWORD now = GetTickCount();
    uint32_t frame = *(volatile uint32_t *)(uintptr_t)VA_FRAME;
    char line[512];
    int used = 0;
    int listed = 0;
    int found = 0;
    double seconds;

    if (g_probe_have && now - g_probe_ms < PROBE_MS) {
        return;
    }
    seconds = (double)(now - g_probe_ms) / 1000.0;
    probe_player(seconds, g_probe_have && frame != g_probe_frame);
    probe_fp(seconds, g_probe_have && frame != g_probe_frame);
    line[0] = '\0';
    for (int i = 0; i < SLOT_COUNT; ++i) {
        uint32_t work = slot_work(VA_SLOTS + (uint32_t)i * SLOT_STRIDE);
        int32_t head = 0;
        int32_t step = 0;
        if (!read_work(work, &head, &step)) {
            g_probe_work[i] = 0;
            continue;
        }
        ++found;
        if (g_probe_have && work == g_probe_work[i] && head != g_probe_head[i] && listed < 8 &&
            used < (int)sizeof(line) - 48) {
            double rate = (double)(int32_t)(head - g_probe_head[i]) / 7680.0 / seconds;
            used += wsprintfA(line + used, " s%d %d.%03d/%d", i, (int)rate,
                              (int)((rate < 0 ? -rate : rate) * 1000.0) % 1000, step);
            ++listed;
        }
        g_probe_work[i] = work;
        g_probe_head[i] = head;
    }
    if (g_probe_have && listed > 0 && frame != g_probe_frame) {
        log_line(0, "anim: %s %.1f ticks/s, timebase %d; clip-s per s / step:%s",
                 g_fast ? "60 Hz" : "30 Hz", (double)(frame - g_probe_frame) / seconds,
                 *(volatile int32_t *)(uintptr_t)VA_ANIM_STEP, line);
    } else if (g_probe_have && (++g_probe_quiet % 10u) == 0u) {
        log_line(0, "anim: %s no moving clip; %d slot(s) with a clip work", g_fast ? "60 Hz" : "30 Hz",
                 found);
    }
    g_probe_frame = frame;
    g_probe_ms = now;
    g_probe_have = 1;
}

/* A clip that is already playing keeps its step (work+0x38) until its next
 * clip or rate change; scale the main clip of every entity slot by the new
 * timebase so a switch does not leave them at half or double speed. */
static void rescale_slot_clips(int fast)
{
    uint32_t seen[SLOT_COUNT];
    int seen_count = 0;
    int scaled = 0;
    /* [tick] anim_step keeps every step in 30 Hz units and scales the advance
     * per tick, so a playing clip is already right at the new rate. */
    for (int i = 0; i < g_count; ++i) {
        if (g_sites[i].knob == SH4_KNOB_TICK_ANIM_STEP && g_sites[i].enabled) {
            log_line(0, "tick: playing clips kept (anim_step: steps do not depend on the rate)");
            return;
        }
    }
    for (int i = 0; i < SLOT_COUNT; ++i) {
        uint32_t work = slot_work(VA_SLOTS + (uint32_t)i * SLOT_STRIDE);
        int dup = 0;
        if (work < 0x10000u) {
            continue;
        }
        for (int j = 0; j < seen_count; ++j) {
            if (seen[j] == work) {
                dup = 1;
                break;
            }
        }
        if (dup) {
            continue;
        }
        seen[seen_count++] = work;
        __try {
            volatile int32_t *step = (volatile int32_t *)(uintptr_t)(work + WORK_STEP);
            *step = fast ? *step / 2 : *step * 2;
            ++scaled;
        } __except (1) {
        }
    }
    log_line(0, "tick: %d playing clip(s) rescaled to the new timebase", scaled);
}

static int switchable(const Sh4Site *site)
{
    if (!site->enabled) {
        return 0;
    }
    switch (site->knob) {
    case SH4_KNOB_PRESENT_FPS:
    case SH4_KNOB_FPS_GLOBAL:
    case SH4_KNOB_ANIM_FPS:
    case SH4_KNOB_TICK_FADE:
    case SH4_KNOB_TICK_GATES:
    case SH4_KNOB_TICK_STEP_RAMP:
    case SH4_KNOB_TICK_FP_BOB:
    case SH4_KNOB_TICK_DIALOGUE:
    case SH4_KNOB_TICK_EYE:
    case SH4_KNOB_TICK_HP_BAR:
    case SH4_KNOB_TICK_TURN:
    case SH4_KNOB_TICK_CLIP_TIME:
    case SH4_KNOB_TICK_TITLE:
    case SH4_KNOB_TICK_PEEPHOLE:
    case SH4_KNOB_TICK_MOUSE:
    case SH4_KNOB_TICK_MOVE:
    case SH4_KNOB_TICK_KNOCK:
    case SH4_KNOB_TICK_DOG_ATTACK:
    case SH4_KNOB_TICK_MEDALLION:
    case SH4_KNOB_TICK_HENRY:
        return 1;
    default:
        return 0; /* the window-view fix is safe at both rates and stays on; the street
                   * wrappers ([tick] street) read the rate themselves */
    }
}

static int game_focused(void)
{
    DWORD pid = 0;
    HWND window = GetForegroundWindow();
    if (window == NULL) {
        return 0;
    }
    GetWindowThreadProcessId(window, &pid);
    return pid == GetCurrentProcessId();
}

static int set_rate(int fast, const char *why)
{
    int fps = fast ? 60 : 30;
    unsigned long long qpf = *(volatile unsigned long long *)(uintptr_t)VA_QPF;
    uint32_t qpc_ok = *(volatile uint32_t *)(uintptr_t)VA_QPC_OK;
    float anim_fps = (float)fps;
    float anim_inv = 1.0f / anim_fps;
    int sites_ok = 0;
    int sites_total = 0;

    if (!qpc_ok || qpf == 0) {
        log_warn("tick: rate switch (%s) ignored, the loop does not use QPC (qpc_ok=%u)", why, qpc_ok);
        return 0;
    }
    for (int i = 0; i < g_count; ++i) {
        if (switchable(&g_sites[i])) {
            ++sites_total;
            sites_ok += patch_set(&g_sites[i], fast);
        }
    }
    *(volatile uint32_t *)(uintptr_t)VA_PERIOD = (uint32_t)(qpf / (unsigned long long)fps);
    *(volatile uint32_t *)(uintptr_t)VA_FPS = (uint32_t)fps;
    patch_rate_changed(fps);
    *(volatile float *)(uintptr_t)VA_ANIM_FPS = anim_fps;
    *(volatile float *)(uintptr_t)VA_ANIM_INV = anim_inv;
    *(volatile int32_t *)(uintptr_t)VA_ANIM_STEP = 7680 / fps;
    if (fast != g_fast) {
        rescale_slot_clips(fast);
    }
    g_fast = fast;
    ++g_switches;
    log_line(0, "tick: %s (%s) at frame %u: period=%u fps=%d anim step=%d, %d/%d sites switched",
             fast ? "60 Hz simulation" : "stock 30 Hz simulation", why,
             *(volatile uint32_t *)(uintptr_t)VA_FRAME,
             *(volatile uint32_t *)(uintptr_t)VA_PERIOD, fps, 7680 / fps, sites_ok, sites_total);
    return 1;
}

/* Menus count time in ticks (fades of 8 per tick, the page slide, pulses), so
 * they run at the stock 30 Hz: the top-level load/save (4) and options (5)
 * states, and every in-game menu (state 6 with 0x0107BF54 != 0; the world is
 * paused behind it). The title (3) runs at 30 Hz too since 0.9.21 (owner: all
 * menus alike until they are all made 60 Hz); [tick] title keeps its fixes for
 * a title run at 60 Hz with menus = 0. */
static const char *menu_name(int32_t state, int32_t ingame)
{
    switch (state) {
    case 3:
        return "title menu";
    case 4:
        return "load/save menu";
    case 5:
        return "options menu";
    case 6:
        break;
    default:
        return NULL;
    }
    switch (ingame) {
    case 0:
        return NULL;
    case -1:
        return "in-game menu opening";
    case 1:
        return "in-game script menu";
    case 2:
        return "pause menu";
    case 3:
        return "memo/map menu";
    case 5:
        return "item menu";
    case 6:
        return "in-game options menu";
    case 8:
        return "in-game menu closing";
    case 9:
        return "quit-to-title prompt";
    default:
        return "in-game menu (other)";
    }
}

static void poll_menu(void)
{
    static int32_t last_state = -100;
    static int32_t last_ingame = -100;
    int32_t state = 0;
    int32_t ingame = 0;
    const char *name;
    int in_menu;
    __try {
        state = *(volatile int32_t *)(uintptr_t)VA_STATE0;
        if (state == 6) {
            ingame = *(volatile int32_t *)(uintptr_t)VA_INGAME_MENU;
            if (ingame == 0 && *(volatile int32_t *)(uintptr_t)VA_INGAME_REQUEST != 0) {
                ingame = -1; /* request pending */
            }
        }
    } __except (1) {
        return;
    }
    if (state == last_state && ingame == last_ingame) {
        return;
    }
    last_state = state;
    last_ingame = ingame;
    name = menu_name(state, ingame);
    in_menu = name != NULL;
    if (state == 6) {
        log_line(0, "tick: game state 6 menu %d %s", ingame, in_menu ? name : "(playing)");
    } else {
        log_line(0, "tick: game state %d %s", state, in_menu ? name : "(not a menu)");
    }
    if (in_menu == g_in_menu) {
        return;
    }
    g_in_menu = in_menu;
    ++g_menu_switches;
    {
        int want = g_user_fast && !g_in_menu;
        if (want != g_fast) {
            set_rate(want, in_menu ? "menu" : "menu closed");
        }
    }
}

static void poll_scene(void)
{
    static uint32_t last_frame_bits;
    static uint32_t last_tick;
    static uint32_t quiet = SCENE_QUIET;
    static float loop_end;
    static int in_loop;
    uint32_t frame_bits = 0;
    uint32_t tick = 0;
    int in_scene;
    __try {
        frame_bits = *(volatile uint32_t *)(uintptr_t)VA_SCENE_FRAME;
        tick = *(volatile uint32_t *)(uintptr_t)VA_TICK;
    } __except (1) {
        return;
    }
    if (tick == last_tick) {
        return;
    }
    if (last_tick == 0) {
        last_frame_bits = frame_bits; /* first sample: nothing to compare yet */
    }
    if (frame_bits != last_frame_bits) {
        float now_frame, was_frame;
        memcpy(&now_frame, &frame_bits, sizeof now_frame);
        memcpy(&was_frame, &last_frame_bits, sizeof was_frame);
        /* A scene that starts over is a loop if it ran to the same end frame
         * as the run before it: an ambient scene in normal play (world 3
         * scene 6 loops one of 86 frames while the player walks around).
         * A drop at any other frame is a new scene. */
        if (quiet < SCENE_QUIET && now_frame + 2.0f < was_frame) {
            int same_end = loop_end > 0.0f && was_frame > loop_end - 3.0f && was_frame < loop_end + 3.0f;
            if (same_end != in_loop) {
                in_loop = same_end;
                log_line(0, "tick: %s at frame %u (scene ran to %.1f)",
                         same_end ? "looping scene, rate key allowed" : "new scene", tick,
                         (double)was_frame);
            }
            loop_end = was_frame;
        }
        quiet = 0;
    } else if (!g_in_menu && quiet < SCENE_QUIET) {
        quiet += tick - last_tick < SCENE_QUIET ? tick - last_tick : SCENE_QUIET;
        if (quiet >= SCENE_QUIET) {
            in_loop = 0;
            loop_end = 0.0f;
        }
    }
    last_frame_bits = frame_bits;
    last_tick = tick;
    in_scene = quiet < SCENE_QUIET && !in_loop;
    if (in_scene != g_in_scene) {
        g_in_scene = in_scene;
        log_line(0, "tick: cutscene %s at frame %u", in_scene ? "running" : "ended", tick);
    }
}

static DWORD WINAPI toggle_thread(LPVOID parameter)
{
    int was_down = 0;
    (void)parameter;
    while (!g_stop) {
        int down = sh4_hotkey_down(SH4_KEY_RATE);
        if (g_scene_lock) {
            poll_scene();
        }
        if (down && !was_down && game_focused() && g_scene_lock && g_in_scene) {
            log_line(0, "tick: rate key ignored during a cutscene (press it again afterwards)");
            osd_show("60/30 Hz switch blocked during cutscene", 1);
        } else if (down && !was_down && game_focused()) {
            g_user_fast = !g_user_fast;
            if (g_in_menu) {
                log_line(0, "tick: rate key -> %s after the menu", g_user_fast ? "60 Hz" : "30 Hz");
                osd_show(g_user_fast ? "60 Hz after the menu" : "30 Hz after the menu", 0);
            } else if (set_rate(g_user_fast, "rate key")) {
                osd_show(g_user_fast ? "60 Hz" : "30 Hz", 0);
            } else {
                g_user_fast = g_fast; /* nothing changed */
                osd_show("60/30 Hz switch failed (see sh4_60fps.log)", 1);
            }
            patch_set_play_rate(g_user_fast ? 60 : 30);
        }
        was_down = down;
        if (g_menus) {
            poll_menu();
        }
        sample_fp();
        sample_turn();
        sample_pickup();
        probe_anim();
        Sleep(2);
    }
    return 0;
}

void tick_toggle_start(const Sh4Site *sites, int count, int menus, int scene_lock)
{
    g_scene_lock = scene_lock;
    g_sites = sites;
    g_count = count;
    g_fast = 1;
    g_user_fast = 1;
    g_menus = menus;
    g_thread = CreateThread(NULL, 0, toggle_thread, NULL, 0, NULL);
    if (g_thread == NULL) {
        log_warn("tick: CreateThread failed (%lu); F7 is not available", GetLastError());
        return;
    }
    if (sh4_hotkey(SH4_KEY_RATE) != 0) {
        log_line(0, "tick: key 0x%02X ([keys] rate_toggle) switches between the 60 Hz simulation and "
                    "stock 30 Hz in game", sh4_hotkey(SH4_KEY_RATE));
    }
    if (menus) {
        log_line(0, "tick: menus run at 30 Hz (title, load/save, options, in-game menus; state 0x%08X, "
                    "in-game 0x%08X)", VA_STATE0, VA_INGAME_MENU);
    }
}

void tick_toggle_stop(void)
{
    if (g_thread != NULL) {
        InterlockedExchange(&g_stop, 1);
        /* Do not wait on the thread under the loader lock; it exits on its own. */
        CloseHandle(g_thread);
        g_thread = NULL;
        log_line(0, "tick: %u rate switch(es), %u menu change(s); ended at %s", g_switches,
                 g_menu_switches, g_fast ? "60 Hz" : "30 Hz");
    }
}

int tick_toggle_status(int *user_fast, int *in_menu)
{
    *user_fast = g_user_fast;
    *in_menu = g_in_menu;
    return g_thread != NULL;
}
