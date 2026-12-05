#include "chain.h"
#include "clock.h"
#include "dlgprobe.h"
#include "hash.h"
#include "crashlog.h"
#include "ini.h"
#include "interp.h"
#include "log.h"
#include "osd.h"
#include "patch.h"
#include "quicksave.h"
#include "paths.h"
#include "report.h"
#include "sitehits.h"
#include "sh4.h"
#include "sites.h"
#include "telemetry.h"
#include "ticktoggle.h"
#include "watch.h"

#include <stdio.h>
#include <string.h>

static Sh4Site g_sites[SH4_SITE_COUNT];

typedef struct KnobState {
    int present;      /* scheduler at 60 Hz */
    int fps_global;   /* fps global / dt at 60 Hz */
    int legacy_130;   /* shared 1/30 constants patched to 1/60 (legacy) */
    int anim;         /* animation clip timebase at 60 Hz */
    int window;       /* window-view tail fix */
    int fade;         /* loop fade step compensated */
    int gates;        /* frame-gate masks doubled */
    int step_ramp;    /* player clip slow-down ramp compensated */
    int fp_bob;       /* first-person bob/footstep phase compensated */
    int interp;       /* item 07 60/30 split */
    int skip_intro;   /* dev: boot straight to the title menu */
    int quicksave_label; /* dev: the quick save slot's row in the save/load list reads Quick save HH:MM */
    int quickload;       /* dev: the save screen's confirm call can pick a slot to load */
    int dialogue;     /* actor dialogue block waits scaled to the tick rate */
    int eye;          /* first-person HUD icon pulse scaled to the tick rate */
    int hp_bar;       /* HP bar blink scaled to the tick rate */
    int turn;         /* player turn step scaled to the tick rate */
    int clip_time;    /* player-action clip frames converted with 1/30, not 1/fps */
    int title;        /* title menu pulse and fade-in scaled to the tick rate */
    int street;       /* street cars and pedestrians outside the window step 30 times per second */
    int peephole;     /* peephole look gain and decay scaled to the tick rate */
    int move;         /* forward-input thresholds and the weapon-ready step scaled to the tick rate */
    int knock;        /* window-knock jolt held rate/30 ticks */
    int anim_step;    /* clip steps in 30 Hz units, advanced by 30/rate */
    int screen_fade;  /* script screen-fade speeds in 30 Hz units */
    int dog_motion;   /* the dog mover moves its table distance x 30 / the current rate per tick */
    int dog_attack;   /* the dogs' per-tick attack/evade rolls keep their chance per second */
    int flame;        /* candle and scene flames animate at their 30 Hz speed */
    int ghost_attack; /* the ghosts' per-tick rolls keep their chance per second */
    int wall_attack;  /* the wall enemies' per-tick rolls keep their chance per second */
    int spring;       /* the enemy sway springs (0x4216D0) swing at their 30 Hz speed */
    int slug;         /* the slugs pause and move their tail as at 30 Hz */
    int giant_head;   /* the giant head's eyes shake as at 30 Hz */
    int enemy_rolls;  /* other enemies' per-tick rolls keep their chance per second */
    int crawler;      /* the enemy 0x476170 pauses, turns and moves its tail as at 30 Hz */
    int haunting;     /* the hauntings in room 302 last as long as at 30 Hz */
    int street_spawn; /* street cars and pedestrians appear as often as at 30 Hz */
    int wanderer; /* the wandering character 0x4E0680 waits, turns and walks as at 30 Hz */
    int objects; /* single scenery objects move as at 30 Hz */
    int effects; /* camera shakes, an event fade, the closing eye and an overlay run as at 30 Hz */
    int crossfade; /* blends between two animation clips last as long as at 30 Hz */
    int rumble; /* gamepad vibration lasts as long as at 30 Hz */
    int approach; /* Henry is moved and turned to an interaction as at 30 Hz */
    int eileen_pose; /* Eileen's head and feet move as at 30 Hz */
    int dogs; /* see tick_dogs in ini.h */
    int grab; /* see tick_grab in ini.h */
    int medallion; /* see tick_medallion in ini.h */
    int look_at; /* see tick_look_at in ini.h */
    int camera; /* see tick_camera in ini.h */
    int henry; /* see tick_henry in ini.h */
    int walkers; /* see tick_walkers in ini.h */
    int play_time; /* see tick_play_time in ini.h */
    int eileen;       /* Eileen walks, turns, waits and recovers as at 30 Hz */
    int voice_sync;   /* subtitles synced to a voice follow its real play position */
    int candle;       /* the place-candle action places it once (0x540110) */
    int load_memory;  /* the end of a game reuses its model pools (0x414A00) */
    int scene_speed;  /* the cutscene motion player steps 30 / the current rate frames per tick */
    int scene_jump;   /* the scene motion stream does not blend across a jump between two 30 Hz frames */
    int mouse;        /* mouse counts per tick scaled to the tick rate */
    int mouse_look;   /* 1:1 first-person mouse look ([input] mouse_look) */
    int mouse_pan;    /* third-person camera pan with the mouse while [input] pan_key is held */
    int pan_level;    /* third-person look yaw about the vertical ([input] pan_level) */
} KnobState;

/* The knob -> site mapping lives in data/sites.json and is generated into
 * Sh4Site.knob. This switch only decides whether the knob is active. */
static int site_enabled(const Sh4Site *site, const KnobState *knobs)
{
    switch (site->knob) {
    case SH4_KNOB_PRESENT_FPS:
        return knobs->present;
    case SH4_KNOB_FPS_GLOBAL:
        return knobs->fps_global;
    case SH4_KNOB_LEGACY_130:
        return knobs->legacy_130;
    case SH4_KNOB_ANIM_FPS:
        return knobs->anim;
    case SH4_KNOB_WINDOW_LOOK:
        return knobs->window;
    case SH4_KNOB_TICK_FADE:
        return knobs->fade;
    case SH4_KNOB_TICK_GATES:
        return knobs->gates;
    case SH4_KNOB_TICK_STEP_RAMP:
        return knobs->step_ramp;
    case SH4_KNOB_TICK_FP_BOB:
        return knobs->fp_bob;
    case SH4_KNOB_INTERP_CAMERA:
        return knobs->interp;
    case SH4_KNOB_DEV_SKIP_INTRO:
        return knobs->skip_intro;
    case SH4_KNOB_DEV_QUICKSAVE_LABEL:
        return knobs->quicksave_label;
    case SH4_KNOB_DEV_QUICKLOAD:
        return knobs->quickload;
    case SH4_KNOB_TICK_DIALOGUE:
        return knobs->dialogue;
    case SH4_KNOB_TICK_EYE:
        return knobs->eye;
    case SH4_KNOB_TICK_HP_BAR:
        return knobs->hp_bar;
    case SH4_KNOB_TICK_TURN:
        return knobs->turn;
    case SH4_KNOB_TICK_CLIP_TIME:
        return knobs->clip_time;
    case SH4_KNOB_TICK_TITLE:
        return knobs->title;
    case SH4_KNOB_TICK_STREET:
        return knobs->street;
    case SH4_KNOB_TICK_PEEPHOLE:
        return knobs->peephole;
    case SH4_KNOB_TICK_MOVE:
        return knobs->move;
    case SH4_KNOB_TICK_KNOCK:
        return knobs->knock;
    case SH4_KNOB_TICK_ANIM_STEP:
        return knobs->anim_step;
    case SH4_KNOB_TICK_SCREEN_FADE:
        return knobs->screen_fade;
    case SH4_KNOB_TICK_SCENE_JUMP:
        return knobs->scene_jump;
    case SH4_KNOB_TICK_SCENE_SPEED:
        return knobs->scene_speed;
    case SH4_KNOB_TICK_DOG_MOTION:
        return knobs->dog_motion;
    case SH4_KNOB_TICK_DOG_ATTACK:
        return knobs->dog_attack;
    case SH4_KNOB_TICK_FLAME:
        return knobs->flame;
    case SH4_KNOB_TICK_GHOST_ATTACK:
        return knobs->ghost_attack;
    case SH4_KNOB_TICK_WALL_ATTACK:
        return knobs->wall_attack;
    case SH4_KNOB_TICK_SPRING:
        return knobs->spring;
    case SH4_KNOB_TICK_SLUG:
        return knobs->slug;
    case SH4_KNOB_TICK_GIANT_HEAD:
        return knobs->giant_head;
    case SH4_KNOB_TICK_ENEMY_ROLLS:
        return knobs->enemy_rolls;
    case SH4_KNOB_TICK_CRAWLER:
        return knobs->crawler;
    case SH4_KNOB_TICK_HAUNTING:
        return knobs->haunting;
    case SH4_KNOB_TICK_STREET_SPAWN:
        return knobs->street_spawn;
    case SH4_KNOB_TICK_WANDERER:
        return knobs->wanderer;
    case SH4_KNOB_TICK_OBJECTS:
        return knobs->objects;
    case SH4_KNOB_TICK_EFFECTS:
        return knobs->effects;
    case SH4_KNOB_TICK_CROSSFADE:
        return knobs->crossfade;
    case SH4_KNOB_TICK_RUMBLE:
        return knobs->rumble;
    case SH4_KNOB_TICK_APPROACH:
        return knobs->approach;
    case SH4_KNOB_TICK_EILEEN_POSE:
        return knobs->eileen_pose;
    case SH4_KNOB_TICK_DOGS:
        return knobs->dogs;
    case SH4_KNOB_TICK_GRAB:
        return knobs->grab;
    case SH4_KNOB_TICK_MEDALLION:
        return knobs->medallion;
    case SH4_KNOB_TICK_LOOK_AT:
        return knobs->look_at;
    case SH4_KNOB_TICK_CAMERA:
        return knobs->camera;
    case SH4_KNOB_TICK_HENRY:
        return knobs->henry;
    case SH4_KNOB_TICK_WALKERS:
        return knobs->walkers;
    case SH4_KNOB_TICK_PLAY_TIME:
        return knobs->play_time;
    case SH4_KNOB_TICK_EILEEN:
        return knobs->eileen;
    case SH4_KNOB_TICK_VOICE_SYNC:
        return knobs->voice_sync;
    case SH4_KNOB_CANDLE:
        return knobs->candle;
    case SH4_KNOB_LOAD_MEMORY:
        return knobs->load_memory;
    case SH4_KNOB_TICK_MOUSE:
        return knobs->mouse;
    case SH4_KNOB_INPUT_MOUSE_LOOK:
        return knobs->mouse_look;
    case SH4_KNOB_INPUT_MOUSE_PAN:
        return knobs->mouse_pan;
    case SH4_KNOB_INPUT_PAN_LEVEL:
        return knobs->pan_level;
    default:
        return 0;
    }
}

/* Strategy A state:
 *   present_fps = 60       the loop runs at 60 Hz
 *   fps_global  = 60       dt = 1/60, while 0x5B7E80 deliberately stays 1/30
 *   anim_fps    = 60       the clip player's own 30.0f timebase becomes 60.0f
 *   [fixes] window_look    the uninitialised window-view tail call
 *   [tick] fade/gates      tick-counted presentation/effects compensation
 * The legacy match_dt=1 key keeps the old M1 behaviour: fps global 60 plus both
 * hard-coded 1/30 constants. Item 07 uses fps_global=30, match_dt=0. */
static void resolve_knobs(const Sh4Config *config, KnobState *knobs, int *effective_fps)
{
    int fps = config->present_fps;
    int want_fps_global = config->fps_global;
    int want_legacy = config->legacy_130;

    memset(knobs, 0, sizeof(*knobs));
    *effective_fps = 30;

    if (!config->core_enabled) {
        log_line(0, "knobs: core disabled -> 0 sites enabled");
        return;
    }

    /* The window-view tail fix is safe at every tick and can be A/B'd alone. */
    knobs->window = config->window_look ? 1 : 0;
    /* So is the Holy Candle fix: it only stops a second match of the same clip frame. */
    knobs->candle = config->candle ? 1 : 0;
    /* A stock leak, no relation to the tick. */
    knobs->load_memory = config->load_memory ? 1 : 0;
    /* Dev only: the boot path and the title idle timer, independent of the tick. */
    knobs->skip_intro = config->dev_skip_intro ? 1 : 0;
    if (knobs->skip_intro) {
        log_line(0, "knobs: [dev] skip_intro=1 -> boot to the title menu, no logos, no intro or "
                    "attract movie");
    }
    /* Dev only: the slot list label of the quick save slot, independent of the tick. */
    knobs->quicksave_label =
        (config->dev_quicksave_label && config->dev_quicksave_slot >= 1) ? 1 : 0;
    knobs->quickload = config->dev_quickload ? 1 : 0;

    /* Backwards compatibility: match_dt=1 meant fps global 60 plus both 1/30
     * constants at 1/60. Keep exactly that behaviour under the old key. */
    if (config->match_dt) {
        want_fps_global = 60;
        want_legacy = 1;
    }
    if (want_fps_global != 30 && want_fps_global != 60) {
        log_warn("knobs: fps_global=%d is not 30 or 60; using 30", want_fps_global);
        want_fps_global = 30;
    }
    if (config->anim_fps != 30 && config->anim_fps != 60) {
        log_warn("knobs: anim_fps=%d is not 30 or 60; using 30", config->anim_fps);
    }

    if (fps != 30 && fps != 60) {
        log_warn("knobs: present_fps=%d is not supported (30 or 60); using 30", fps);
        fps = 30;
    }
    if (fps > 30 && !config->experimental) {
        log_warn("knobs: present_fps=%d refused because experimental=0; using stock 30 "
                 "(a raised tick rate changes game speed)", fps);
        fps = 30;
    }

    if (fps == 30) {
        if (want_fps_global != 30) {
            log_warn("knobs: fps_global=60 ignored at present_fps=30");
        }
        if (want_legacy) {
            log_warn("knobs: legacy_130=1 ignored at present_fps=30");
        }
        if (config->anim_fps != 30) {
            log_warn("knobs: anim_fps=60 ignored at present_fps=30");
        }
        if (config->tick_fade || config->tick_gates || config->tick_step_ramp ||
            config->tick_fp_bob || config->tick_dialogue || config->tick_eye ||
            config->tick_hp_bar || config->tick_turn || config->tick_clip_time ||
            config->tick_title || config->tick_street || config->tick_peephole ||
            config->tick_mouse || config->tick_move || config->tick_knock || config->tick_anim_step ||
            config->tick_screen_fade || config->tick_scene_jump ||
            config->tick_scene_speed || config->tick_dog_motion || config->tick_dog_attack ||
            config->tick_flame || config->tick_ghost_attack || config->tick_wall_attack ||
            config->tick_voice_sync || config->tick_spring || config->tick_slug ||
            config->tick_giant_head || config->tick_eileen ||
            config->tick_enemy_rolls || config->tick_crawler || config->tick_haunting ||
            config->tick_street_spawn ||
            config->tick_wanderer ||
            config->tick_objects ||
            config->tick_effects ||
            config->tick_crossfade ||
            config->tick_rumble ||
            config->tick_approach ||
            config->tick_eileen_pose || config->tick_dogs ||
            config->tick_grab ||
            config->tick_medallion ||
            config->tick_look_at ||
            config->tick_camera ||
            config->tick_henry ||
            config->tick_walkers ||
            config->tick_play_time) {
            log_warn("knobs: [tick] keys ignored at present_fps=30");
        }
        log_line(0, "knobs: present_fps=30 -> stock clock (window fix=%d, dev skip_intro=%d)",
                 knobs->window, knobs->skip_intro);
        return;
    }

    knobs->present = 1;
    knobs->fps_global = want_fps_global == 60 ? 1 : 0;
    knobs->legacy_130 = (knobs->fps_global && want_legacy) ? 1 : 0;
    knobs->anim = (knobs->fps_global && config->anim_fps == 60) ? 1 : 0;
    knobs->fade = config->tick_fade ? 1 : 0;
    knobs->gates = (knobs->fps_global && config->tick_gates) ? 1 : 0;
    knobs->step_ramp = (knobs->fps_global && config->tick_step_ramp) ? 1 : 0;
    knobs->fp_bob = (knobs->fps_global && config->tick_fp_bob) ? 1 : 0;
    /* 0x44C3E0 is only called from Eileen's update, and [tick] eileen already counts its lines 30 times
     * a second. With the doubled wait on top, her lines ran at half speed (0.6.0). */
    knobs->dialogue = (knobs->fps_global && config->tick_dialogue && !config->tick_eileen) ? 1 : 0;
    knobs->eye = (knobs->fps_global && config->tick_eye) ? 1 : 0;
    knobs->hp_bar = (knobs->fps_global && config->tick_hp_bar) ? 1 : 0;
    knobs->turn = (knobs->fps_global && config->tick_turn) ? 1 : 0;
    /* Only correct while clip frames are 1/30 s, i.e. with the animation timebase fix. */
    knobs->clip_time = (knobs->anim && config->tick_clip_time) ? 1 : 0;
    knobs->title = (knobs->fps_global && config->tick_title) ? 1 : 0;
    knobs->street = (knobs->fps_global && config->tick_street) ? 1 : 0;
    knobs->peephole = (knobs->fps_global && config->tick_peephole) ? 1 : 0;
    knobs->move = (knobs->fps_global && config->tick_move) ? 1 : 0;
    knobs->knock = (knobs->fps_global && config->tick_knock) ? 1 : 0;
    knobs->anim_step = (knobs->fps_global && config->tick_anim_step) ? 1 : 0;
    knobs->screen_fade = (knobs->fps_global && config->tick_screen_fade) ? 1 : 0;
    knobs->scene_jump = (knobs->fps_global && config->tick_scene_jump) ? 1 : 0;
    knobs->scene_speed = (knobs->fps_global && config->tick_scene_speed) ? 1 : 0;
    knobs->dog_motion = (knobs->fps_global && config->tick_dog_motion) ? 1 : 0;
    knobs->dog_attack = (knobs->fps_global && config->tick_dog_attack) ? 1 : 0;
    knobs->flame = (knobs->fps_global && config->tick_flame) ? 1 : 0;
    knobs->ghost_attack = (knobs->fps_global && config->tick_ghost_attack) ? 1 : 0;
    knobs->wall_attack = (knobs->fps_global && config->tick_wall_attack) ? 1 : 0;
    knobs->spring = (knobs->fps_global && config->tick_spring) ? 1 : 0;
    knobs->slug = (knobs->fps_global && config->tick_slug) ? 1 : 0;
    knobs->giant_head = (knobs->fps_global && config->tick_giant_head) ? 1 : 0;
    knobs->enemy_rolls = (knobs->fps_global && config->tick_enemy_rolls) ? 1 : 0;
    knobs->crawler = (knobs->fps_global && config->tick_crawler) ? 1 : 0;
    knobs->haunting = (knobs->fps_global && config->tick_haunting) ? 1 : 0;
    knobs->street_spawn = (knobs->fps_global && config->tick_street_spawn) ? 1 : 0;
    knobs->wanderer = (knobs->fps_global && config->tick_wanderer) ? 1 : 0;
    knobs->objects = (knobs->fps_global && config->tick_objects) ? 1 : 0;
    knobs->effects = (knobs->fps_global && config->tick_effects) ? 1 : 0;
    knobs->crossfade = (knobs->fps_global && config->tick_crossfade) ? 1 : 0;
    knobs->rumble = (knobs->fps_global && config->tick_rumble) ? 1 : 0;
    knobs->approach = (knobs->fps_global && config->tick_approach) ? 1 : 0;
    knobs->eileen_pose = (knobs->fps_global && config->tick_eileen_pose) ? 1 : 0;
    knobs->dogs = (knobs->fps_global && config->tick_dogs) ? 1 : 0;
    knobs->grab = (knobs->fps_global && config->tick_grab) ? 1 : 0;
    knobs->medallion = (knobs->fps_global && config->tick_medallion) ? 1 : 0;
    knobs->look_at = (knobs->fps_global && config->tick_look_at) ? 1 : 0;
    knobs->camera = (knobs->fps_global && config->tick_camera) ? 1 : 0;
    knobs->henry = (knobs->fps_global && config->tick_henry) ? 1 : 0;
    knobs->walkers = (knobs->fps_global && config->tick_walkers) ? 1 : 0;
    knobs->play_time = (knobs->fps_global && config->tick_play_time) ? 1 : 0;
    knobs->eileen = (knobs->fps_global && config->tick_eileen) ? 1 : 0;
    knobs->voice_sync = (knobs->fps_global && config->tick_voice_sync) ? 1 : 0;
    knobs->mouse = (knobs->fps_global && config->tick_mouse) ? 1 : 0;
    knobs->mouse_look = config->input_mouse_look ? 1 : 0;
    knobs->mouse_pan = config->input_pan_key != 0 ? 1 : 0;
    knobs->pan_level = config->input_pan_level ? 1 : 0;
    knobs->interp = (config->interp_camera == 1 || config->interp_camera == 2) &&
                    !knobs->fps_global && !knobs->legacy_130;

    *effective_fps = knobs->fps_global ? 60 : 30;

    log_line(0, "knobs: present=%d fps_global=%d legacy_130=%d anim=%d window=%d fade=%d gates=%d "
                "step_ramp=%d fp_bob=%d dialogue=%d eye=%d hp_bar=%d turn=%d clip_time=%d title=%d street=%d peephole=%d move=%d knock=%d anim_step=%d scene_jump=%d scene_speed=%d dog_motion=%d dog_attack=%d flame=%d ghost_attack=%d wall_attack=%d spring=%d slug=%d giant_head=%d enemy_rolls=%d crawler=%d haunting=%d eileen=%d voice_sync=%d screen_fade=%d mouse=%d interp=%d", knobs->present, knobs->fps_global,
             knobs->legacy_130, knobs->anim, knobs->window, knobs->fade, knobs->gates,
             knobs->step_ramp, knobs->fp_bob, knobs->dialogue, knobs->eye, knobs->hp_bar, knobs->turn, knobs->clip_time, knobs->title, knobs->street, knobs->peephole, knobs->move, knobs->knock, knobs->anim_step, knobs->scene_jump, knobs->scene_speed, knobs->dog_motion, knobs->dog_attack, knobs->flame, knobs->ghost_attack, knobs->wall_attack, knobs->spring, knobs->slug, knobs->giant_head, knobs->enemy_rolls, knobs->crawler, knobs->haunting, knobs->eileen, knobs->voice_sync, knobs->screen_fade, knobs->mouse, knobs->interp);
    log_line(0, "knobs: tick (0.7): street_spawn=%d wanderer=%d objects=%d effects=%d crossfade=%d rumble=%d approach=%d eileen_pose=%d",
             knobs->street_spawn,
             knobs->wanderer,
             knobs->objects,
             knobs->effects,
             knobs->crossfade,
             knobs->rumble,
             knobs->approach,
             knobs->eileen_pose);
    log_line(0, "knobs: tick (0.8): dogs=%d grab=%d medallion=%d look_at=%d camera=%d henry=%d walkers=%d play_time=%d",
             knobs->dogs, knobs->grab, knobs->medallion, knobs->look_at, knobs->camera, knobs->henry,
             knobs->walkers, knobs->play_time);
    if (config->tick_clip_time && !knobs->anim) {
        log_warn("knobs: [tick] clip_time=1 ignored because anim_fps is not 60 (clip frames are "
                 "only 1/30 s with the animation timebase fix)");
    }
    if (config->tick_dialogue && !knobs->fps_global) {
        log_warn("knobs: [tick] dialogue=1 ignored because the simulation is not at 60 Hz");
    } else if (config->tick_dialogue && config->tick_eileen) {
        log_line(0, "knobs: [tick] dialogue is covered by eileen=1; its site stays stock");
    }

    if (knobs->fps_global) {
        log_line(0, "knobs: dt matches the 60 Hz tick; 0x5B7E80 stays 1/30 unless legacy_130=1");
    } else {
        log_warn("knobs: dt stays 1/30 while the loop runs at 60 Hz; dt-scaled motion runs 2x fast "
                 "(split diagnostic, expected)");
    }
    if (knobs->legacy_130) {
        log_warn("knobs: legacy_130 patches the shared 1/30 constant; 48 of its 66 readers are "
                 "reference frame durations and will run at half the intended wall-clock length "
                 "(the film grain covers half the screen). Keep it off for strategy A");
    }
    if (want_legacy && !knobs->fps_global) {
        log_warn("knobs: legacy_130=1 ignored because fps_global is 30");
    }
    if (knobs->fps_global && !knobs->anim) {
        log_warn("knobs: anim_fps=30 with fps_global=60: every clip and animation event runs 2x; "
                 "set anim_fps=60 for a real 60 Hz simulation");
    }
    if (config->anim_fps == 60 && !knobs->fps_global) {
        log_warn("knobs: anim_fps=60 ignored because fps_global is 30");
    }
    if (config->tick_fp_bob && !knobs->fps_global) {
        log_warn("knobs: [tick] fp_bob=1 ignored because the simulation is not at 60 Hz");
    }
    if (config->tick_step_ramp && !knobs->fps_global) {
        log_warn("knobs: [tick] step_ramp=1 ignored because the simulation is not at 60 Hz");
    }
    if (config->tick_gates && !knobs->fps_global) {
        log_warn("knobs: [tick] gates=1 ignored because the simulation is not at 60 Hz");
    }
    if (knobs->interp) {
        log_line(0, "knobs: interp camera=%d split active (fps_global=30, loop 60)",
                 config->interp_camera);
    }
    if ((config->interp_camera == 1 || config->interp_camera == 2) && knobs->fps_global) {
        log_warn("knobs: [interp] camera ignored because fps_global=60 (strategy A, not the split)");
    }
    if (config->interp_replay && knobs->fps_global) {
        log_warn("knobs: [interp] replay ignored because fps_global=60 (replay needs the stock "
                 "30 Hz tick)");
    }
}

static void log_file_info(const wchar_t *label, const wchar_t *path,
                          unsigned long long size, const char *sha256)
{
    if (sha256[0] != '\0') {
        log_line(0, "%ls: %ls size=%llu sha256=%s", label, path, size, sha256);
    } else {
        log_warn("%ls: cannot read %ls", label, path);
    }
}

static void on_process_attach(HINSTANCE instance)
{
    wchar_t dir[MAX_PATH];
    wchar_t self[MAX_PATH];
    wchar_t exe[MAX_PATH];
    char self_sha256[65] = "";
    char exe_sha256[65] = "";
    unsigned long long self_size = 0;
    unsigned long long exe_size = 0;
    Sh4Config config;
    Sh4PatchSummary summary;
    KnobState knobs;
    int effective_fps = 30;
    int build_ok = 0;

    if (!sh4_module_dir(instance, dir)) {
        return;
    }
    log_open(dir);

    log_line(0, "sh4-60fps %s loaded", SH4_VERSION);

    if (GetModuleFileNameW(instance, self, MAX_PATH) > 0) {
        sh4_file_info(self, &self_size, self_sha256);
        log_file_info(L"dll", self, self_size, self_sha256);
    }

    /* The running exe, whatever its file name. Every site, stub and return address
     * was proven on one build; on any other the mod changes nothing in the game
     * (a partial patch is worse than the stock 30 Hz). */
    exe[0] = L'\0';
    if (GetModuleFileNameW(NULL, exe, MAX_PATH) > 0 && sh4_file_info(exe, &exe_size, exe_sha256)) {
        build_ok = exe_size == SH4_EXE_SIZE && _stricmp(exe_sha256, SH4_EXE_SHA256) == 0;
        log_line(0, "build: %ls size=%llu sha256=%s match=%s", exe, exe_size, exe_sha256,
                 build_ok ? "yes" : "no");
    } else {
        log_warn("build: cannot read the game exe %ls", exe);
    }
    if (!build_ok) {
        log_warn("build: not the supported game (GOG Silent Hill 4, %ls, %u bytes, sha256 %.8s...); "
                 "sh4_60fps.ini is ignored and nothing in the game is changed",
                 SH4_EXE_NAME, SH4_EXE_SIZE, SH4_EXE_SHA256);
    }

    chain_init(dir);

    ini_defaults(&config);
    ini_load(dir, &config);
    if (!build_ok) {
        int level = config.core_log;
        ini_defaults(&config);
        config.core_log = level;
        config.keys[SH4_KEY_RATE] = 0;
    }
    ini_set_hotkeys(&config);
    log_set_level(config.core_log);

    log_line(0, "ini: core.enabled=%d core.log=%d", config.core_enabled, config.core_log);
    log_line(0, "ini: keys rate_toggle=0x%02X watch=0x%02X redraw_cycle=0x%02X blend_cycle=0x%02X "
                "mark=0x%02X report=0x%02X", config.keys[SH4_KEY_RATE], config.keys[SH4_KEY_WATCH],
             config.keys[SH4_KEY_REDRAW], config.keys[SH4_KEY_BLEND], config.keys[SH4_KEY_MARK],
             config.keys[SH4_KEY_REPORT]);
    log_line(0, "ini: time.present_fps=%d fps_global=%d legacy_130=%d anim_fps=%d match_dt=%d "
                "experimental=%d", config.present_fps, config.fps_global, config.legacy_130,
             config.anim_fps, config.match_dt, config.experimental);
    log_line(0, "ini: fixes.window_look=%d tick.fade=%d tick.gates=%d tick.step_ramp=%d "
                "tick.fp_bob=%d tick.dialogue=%d tick.eye=%d tick.hp_bar=%d tick.turn=%d tick.clip_time=%d tick.title=%d tick.street=%d tick.peephole=%d tick.move=%d tick.knock=%d tick.anim_step=%d tick.scene_jump=%d tick.scene_speed=%d tick.dog_motion=%d tick.dog_attack=%d tick.flame=%d tick.ghost_attack=%d tick.wall_attack=%d tick.spring=%d tick.slug=%d tick.giant_head=%d tick.enemy_rolls=%d tick.crawler=%d tick.haunting=%d tick.eileen=%d tick.voice_sync=%d tick.screen_fade=%d tick.mouse=%d tick.menus=%d tick.scene_lock=%d dev.skip_intro=%d",
             config.window_look, config.tick_fade, config.tick_gates, config.tick_step_ramp,
             config.tick_fp_bob, config.tick_dialogue, config.tick_eye, config.tick_hp_bar, config.tick_turn, config.tick_clip_time, config.tick_title, config.tick_street, config.tick_peephole, config.tick_move, config.tick_knock, config.tick_anim_step, config.tick_scene_jump, config.tick_scene_speed, config.tick_dog_motion, config.tick_dog_attack, config.tick_flame, config.tick_ghost_attack, config.tick_wall_attack, config.tick_spring, config.tick_slug, config.tick_giant_head, config.tick_enemy_rolls, config.tick_crawler, config.tick_haunting, config.tick_eileen, config.tick_voice_sync, config.tick_screen_fade, config.tick_mouse, config.tick_menus, config.tick_scene_lock, config.dev_skip_intro);
    log_line(0, "ini: tick (0.7): street_spawn=%d wanderer=%d objects=%d effects=%d crossfade=%d rumble=%d approach=%d eileen_pose=%d",
             config.tick_street_spawn,
             config.tick_wanderer,
             config.tick_objects,
             config.tick_effects,
             config.tick_crossfade,
             config.tick_rumble,
             config.tick_approach,
             config.tick_eileen_pose);
    log_line(0, "ini: tick (0.8): dogs=%d grab=%d medallion=%d look_at=%d camera=%d henry=%d walkers=%d play_time=%d",
             config.tick_dogs, config.tick_grab, config.tick_medallion, config.tick_look_at, config.tick_camera, config.tick_henry,
             config.tick_walkers, config.tick_play_time);
    log_line(0, "ini: interp.camera=%d interp.actors=%d interp.replay=%d interp.blend=%d "
                "interp.redraw_targets=%d telemetry.csv=%d "
                "telemetry.flush_frames=%d telemetry.census=%d",
             config.interp_camera, config.interp_actors, config.interp_replay,
             config.interp_blend, config.interp_redraw_targets,
             config.telemetry_csv, config.telemetry_flush_frames, config.telemetry_census);
    if (config.core_enabled) {
        log_line(0, "core: enabled=1, knobs active");
    } else {
        log_line(0, "core: enabled=0, verify and log only");
    }

    resolve_knobs(&config, &knobs, &effective_fps);
    if (!knobs.interp) {
        config.interp_camera = 0;
    }
    if (knobs.fps_global) {
        config.interp_replay = 0;
    }

    memcpy(g_sites, kSh4Sites, sizeof(g_sites));
    for (int i = 0; i < SH4_SITE_COUNT; ++i) {
        g_sites[i].enabled = (uint8_t)site_enabled(&g_sites[i], &knobs);
    }
    patch_set_mouse_look(config.input_mouse_sens_x, config.input_mouse_sens_y);
    patch_set_debug_cam(config.debug_cam);
    patch_set_mouse_pan(config.input_pan_key, config.input_pan_invert_x, config.input_pan_invert_y,
                        config.input_pan_range_x, config.input_pan_range_y);
    patch_bind_operands(g_sites, SH4_SITE_COUNT, effective_fps);
    if (config.debug_site_hits && build_ok) {
        site_hits_bind(g_sites, SH4_SITE_COUNT, effective_fps);
    }
    if (config.input_mouse_look) {
        log_line(0, "input: first-person mouse look 1:1, sensitivity x %d%% y %d%% of 1/360 rad per count",
                 config.input_mouse_sens_x, config.input_mouse_sens_y);
    }
    if (config.input_pan_key != 0) {
        log_line(0, "input: third-person camera pan while key 0x%02X is held, range %d x %d degrees%s",
                 config.input_pan_key, config.input_pan_range_x, config.input_pan_range_y,
                 config.input_pan_level ? ", level aim" : "");
    }

    if (!build_ok) {
        /* Not even read: on another build a site's RVA may lie outside the image. */
        memset(&summary, 0, sizeof(summary));
        log_line(0, "sites: not checked (unsupported build); patches: 0 applied");
    } else {
        patch_apply(g_sites, SH4_SITE_COUNT, &summary);
        log_line(0, "sites: %d/%d verified, %d disabled", summary.verified, summary.total,
                 summary.disabled);
        if (summary.verify_failed != 0 || summary.write_failed != 0 || summary.blocked != 0) {
            log_line(0, "patches: %d applied, %d disabled, %d blocked, %d verify-failed, %d write-failed",
                     summary.applied, summary.disabled, summary.blocked, summary.verify_failed,
                     summary.write_failed);
        } else {
            log_line(0, "patches: %d applied, %d disabled", summary.applied, summary.disabled);
        }
    }

    if (knobs.present || knobs.fps_global) {
        clock_probe_start(effective_fps);
    }
    log_line(0, "ini: fixes.candle=%d fixes.load_memory=%d debug.crash_log=%d osd.rate=%d osd.quicksave=%d",
             config.candle, config.load_memory, config.debug_crash_log, config.osd_rate, config.osd_quicksave);
    osd_configure(config.osd_rate, config.osd_quicksave);
    if (knobs.present && knobs.fps_global && summary.verify_failed == 0 && summary.blocked == 0 &&
        summary.write_failed == 0) {
        tick_toggle_start(g_sites, SH4_SITE_COUNT, config.tick_menus, config.tick_scene_lock);
    }

    crashlog_start(config.debug_crash_log);
    watch_start(config.debug_watch1, config.debug_watch2, config.debug_exec1, config.debug_exec2,
                config.debug_watch_file);
    if (config.debug_dialogue) {
        dlg_probe_start();
    }
    trace_start(config.debug_trace);
    report_start(dir);
    quicksave_configure(config.dev_quicksave_slot, config.dev_quicksave_label, config.dev_quicksave_menu, dir);
    quickload_configure(config.dev_quickload);
    if (config.debug_entities) {
        entity_probe_start();
    }
    telemetry_configure(&config, dir, exe_sha256, self_sha256, &summary);
    interp_configure(&config);
}

static void on_process_detach(int process_terminating)
{
    interp_shutdown();
    telemetry_shutdown();
    clock_probe_stop();
    tick_toggle_stop();
    watch_stop();
    crashlog_stop();
    dlg_probe_stop();
    trace_stop();
    report_stop();
    entity_probe_stop();
    site_hits_dump("exit");
    patch_restore();
    if (process_terminating) {
        log_line(0, "process exit");
    } else {
        log_line(0, "unloaded");
    }
    log_close();
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        on_process_attach(instance);
    } else if (reason == DLL_PROCESS_DETACH) {
        on_process_detach(reserved != NULL);
    }
    return TRUE;
}
