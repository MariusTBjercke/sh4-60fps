#pragma once

#include <windows.h>

/* sh4_60fps.ini: defaults from docs/architecture/DLL.md, "every key off". */

/* [keys]: in-game hotkeys, each a Windows virtual-key code (0 = off). */
enum {
    SH4_KEY_RATE,   /* rate_toggle: 60 <-> 30 Hz (default F7) */
    SH4_KEY_WATCH,  /* watch: [debug] watch/exec capture (off by default; F6 in dev inis) */
    SH4_KEY_REDRAW, /* redraw_cycle: [interp] redraw_targets mode (off by default; F8) */
    SH4_KEY_BLEND,  /* blend_cycle: [interp] replay/blend mode (off by default; F9) */
    SH4_KEY_MARK,   /* mark: [telemetry] marker row (off by default; F11) */
    SH4_KEY_REPORT, /* report: write a bug report file (off by default; F12 in the shipped ini) */
    SH4_KEY_QUICKSAVE, /* quicksave: dev save anywhere into [dev] quicksave_slot (off by default) */
    SH4_KEY_QUICKLOAD, /* quickload: dev load list in free play, Shift = the latest save ([dev] quickload; off by default) */
    SH4_KEY_COUNT
};

typedef struct Sh4Config {
    int core_enabled;
    int core_log;

    int present_fps;
    int match_dt;       /* legacy: 1 = fps_global 60 + legacy_130 1 (old M1 experiment) */
    int experimental;
    int fps_global;     /* 30 or 60: the fps global, i.e. dt = 1/fps_global */
    int legacy_130;     /* 1 = legacy: patch the shared 1/30 constants to 1/60 */
    int anim_fps;       /* 30 or 60: the animation clip timebase (0x417DF0) */
    int window_look;    /* 1 = window-view crash fix (0x54FCB1) */
    int candle;         /* 1 = Holy Candle crash fix: the place-candle action matches its clip frame once (0x540245) */
    int load_memory;    /* 1 = the end of a game (0x414A00) reuses its model pools instead of allocating new ones each time (stock leak, 333 KB per load) */
    int tick_fade;      /* 1 = halve the loop fade step at 60 Hz (0x41514A) */
    int tick_gates;     /* 1 = double the frame-gate masks at 60 Hz */
    int tick_step_ramp; /* 1 = halve the per-tick decrement of the player clip slow-down at 60 Hz */
    int tick_fp_bob;    /* 1 = halve the first-person head-bob/footstep phase step at 60 Hz */
    int tick_dialogue;  /* 1 = actor dialogue block waits (0x44C4D4) scaled to the tick rate */
    int tick_eye;       /* 1 = first-person HUD icon pulse (0x4F4D4F) scaled to the tick rate */
    int tick_hp_bar;    /* 1 = HP bar blink (0x50E0F0) scaled to the tick rate */
    int tick_turn;      /* 1 = player turn step (0x52D865, 0x5345AB, 0x534649) scaled to the tick rate */
    int tick_clip_time; /* 1 = player-action clip frames to seconds with 1/30, not 1/fps (22 calls) */
    int input_mouse_look;   /* [input] mouse_look: 1 = 1:1 first-person mouse look */
    int input_mouse_sens_x; /* [input] mouse_sens_x: percent of 1/360 rad per count (default 100) */
    int input_pan_invert_x; /* [input] pan_invert_x: 1 = flip that axis (0: the view follows the mouse) */
    int input_pan_invert_y;
    int input_pan_level;    /* [input] pan_level: 1 = third-person look yaw about the vertical */
    int input_pan_range_x;  /* [input] pan_range_x: pan limit in degrees (default 45) */
    int input_pan_range_y;  /* [input] pan_range_y: degrees (default 25) */
    int input_pan_key;      /* [input] pan_key: virtual-key code that enables the third-person mouse pan (0 = off) */
    int input_mouse_sens_y; /* [input] mouse_sens_y: percent (default 100) */
    int tick_mouse;     /* 1 = mouse counts per tick (x 1/24, nine sites) scaled to the tick rate */
    int tick_move;      /* 1 = thresholds on the per-tick forward input and the weapon-ready step scaled to the tick rate */
    int tick_anim_step; /* 1 = clip steps in 30 Hz units, advanced by 30/rate (0x4192A0, 0x4184D0) */
    int tick_dog_attack;  /* 1 = the dogs' per-tick attack/evade rolls (rand() % 30/10/15/45 at 0x48FE31, 0x48DE3A, 0x48DEA3, 0x48DEE0) use a divisor x rate/30 */
    int tick_flame;       /* 1 = candle and scene flame/glow frames (CALL 0x545A50 at 0x53FCEB, CALL 0x5461D0 at 0x508399) step 30/rate times per tick */
    int tick_ghost_attack; /* 1 = the world 2 ghosts' per-tick rolls (CALL 0x4215D0 at 0x4AD983, 0x4AE744, 0x4B02A4, 0x4B08CF, 0x4B0AEF, 0x4B252A) keep their chance per second */
    int tick_wall_attack; /* 1 = the wall enemies' per-tick rolls in their hiding state (CALL 0x4215D0 at 0x49D305, 0x49D3E0, 0x49D3FF) keep their chance per second */
    int tick_spring;      /* 1 = the sway spring 0x4216D0 (25 callers, JMP at its entry) and the peephole creatures' decay/follow (0x4ACA49, 0x4ACC47/58/6B) keep their 30 Hz speed */
    int tick_slug;        /* 1 = the slugs' crawl pause roll (CALL 0x4215D0 at 0x489A6E), tail factor ramp (0x4898DB, 0x4898F8) and tail follow (CALL 0x48A080 at 0x48BD66) and turn per tick (CALL 0x421B30 at 0x48980D) keep their 30 Hz timing */
    int tick_giant_head;  /* 1 = the eyes of the giant head in the hospital (update 0x4E2EB0) get a new random shake 30 times a second */
    int tick_enemy_rolls; /* 1 = 23 per-tick rolls of other enemies (CALL 0x4215D0, docs/re/TICK-IDIOMS.md section 2) keep their chance per second */
    int tick_crawler;     /* 1 = the crawling enemy 0x476170: pause roll (0x47564D), tail ramp (0x47581D, 0x47583A, 0x475B18, 0x475B35), turn (CALL 0x421B30 at 0x475766, 0x475A5E) and tail follow (CALL 0x475BC0 at 0x476198) keep their 30 Hz timing */
    int tick_haunting;    /* 1 = the hauntings in room 302 age 30 ticks a second (CALL 0x547CB0 at 0x548249) and the time away is counted in 30 Hz ticks (CALL 0x4F75C0 at 0x547D93); the rattling windows, telephone, dolls, clock, television, picture, sofa, flesh and figure keep their 30 Hz timing */
    int tick_street_spawn; /* 1 = the spawners of the street cars and pedestrians outside the window (0x54E1A0, 0x550B10) step 30 times a second */
    int tick_wanderer; /* 1 = the wandering character in world 3 scene 20 (update 0x4E0680) waits, turns and walks on 30 ticks a second */
    int tick_objects; /* 1 = scenery objects that count ticks move at their 30 Hz speed: 0x4DD550, 0x4D56A0, 0x4EA710, 0x4DBC90, 0x4E58B0, 0x4E7270, 0x4E28E0, 0x4E3D20, 0x54F770 */
    int tick_effects; /* 1 = small screen effects at their 30 Hz speed: camera shake signs (0x4DFB7C, 0x4E355A, 0x4E3997), an event fade (0x4E7B30), the closing interaction eye (0x4F4D16), the overlay 0x443310 */
    int tick_crossfade; /* 1 = blends between two animation clips (0x419500) last as long as at 30 Hz, for every character */
    int tick_rumble; /* 1 = gamepad vibration (0x4F81B0) lasts as long as at 30 Hz */
    int tick_approach; /* 1 = Henry is eased to a fixed place (0x5424F0) and turned to an interaction (0x5010E0) as at 30 Hz */
    int tick_dogs; /* 1 = dogs turn, weave, turn their heads and step as at 30 Hz, and give up a chase when stuck as at 30 Hz (0x48D560, 0x48D3E0, 0x48C9D0, 0x48C250, 0x48D9C0) */
    int tick_grab; /* 1 = shaking off a grab takes as much movement as at 30 Hz (0x53C716) */
    int tick_medallion; /* 1 = the least damage the Saint Medallion does to ghosts is the same per second (0x53ABAB, 0x53ABF4) */
    int tick_look_at; /* 1 = the first-person view turns to an object (0x4FFDA0) and back to level (0x52DD5D) at its 30 Hz speed */
    int tick_camera; /* 1 = the third-person camera follows Henry's height at its 30 Hz speed (0x4FE7D8) */
    int tick_henry; /* 1 = Henry's idle animation, breathlessness and head turn at their 30 Hz speed (0x5385E7, 0x538596, 0x534150) */
    int tick_walkers; /* 1 = the follower in world 2 (0x4ED000) and Eileen in the last fight (0x44B110) walk, turn and wait as at 30 Hz */
    int tick_play_time; /* 1 = the play time in the save list and on the result screen is divided by the rate of the game, not of the menu (0x4F7609, 0x4F75DD) */
    int tick_eileen_pose; /* 1 = Eileen's head turn (0x43D950) and foot placement (0x43D120, 0x43D290, 0x43D3E0) move as at 30 Hz */
    int tick_eileen;      /* 1 = Eileen (update 0x44ADE0) decides, waits and recovers on 30 ticks a second and walks with steps x 30/rate on every tick */
    int tick_voice_sync;  /* 1 = the voice play position for synced subtitles (CALL 0x40D390 at 0x40BB9A, ticks x 100/30) is scaled by 30/rate */
    int tick_dog_motion;  /* 1 = the dog mover 0x48CF30 moves its table distance x 30 / the current rate per tick (0x48CFC2, 0x48D21E) */
    int tick_scene_speed; /* 1 = the cutscene motion player steps 30 / the current rate frames per tick (0x560A6E) */
    int tick_scene_jump; /* 1 = the scene motion stream does not blend across a jump between two 30 Hz frames (0x5604DC, 0x5605FC) */
    int tick_screen_fade; /* 1 = script screen-fade speeds (0x565CB0) in 30 Hz units, stepped by 30/rate (0x565CD0) */
    int tick_knock;     /* 1 = the window-knock jolt (0x54C690) held rate/30 ticks */
    int tick_peephole;  /* 1 = peephole look gain/decay (0x508930, 0x508BC0) scaled to the tick rate */
    int tick_street;    /* 1 = street cars/pedestrians outside the window update 30 times per second */
    int tick_title;     /* 1 = title menu pulse (0x5289AA) and fade-in steps scaled to the tick rate */
    int tick_menus;     /* 1 = run the stock 30 Hz simulation while a menu state is active */
    int tick_scene_lock; /* 1 = the rate key is ignored while a cutscene plays (scene player frame 0x01076DC0 moving) */
    int osd_rate;       /* [osd] rate: 1 = show the new rate (or why it was refused) on screen for ~2 s after the rate key */
    int osd_quicksave;  /* [osd] quicksave: 1 = show "Saved to slot N" (or why not) on screen for ~2 s after the quick save key */
    int dev_quicksave_slot; /* [dev] quicksave_slot: 1..30, 0 = off */
    int dev_quicksave_label; /* [dev] quicksave_label: 1 = that slot's row in the save/load list reads Quick save HH:MM */
    int dev_quickload; /* [dev] quickload: 1 = the quick load key opens the save screen as a load list; Shift + key loads the latest save; 2 = the same, without the title */
    int dev_quicksave_menu; /* [dev] quicksave_menu: 1 = the quick save key opens the game's save screen (the red notebook's) anywhere */
    int dev_skip_intro; /* 1 = dev: boot straight to the title menu, no attract movie */

    int interp_camera;
    int interp_actors;
    int interp_replay;      /* 1: present each frame twice, the second a replay (item 07 v0) */
    int interp_blend;       /* 1: the first present blends VS constants of ticks N-1 and N (v1) */
    int interp_redraw_targets; /* 0 keep all offscreen targets, 1 redraw full-screen ones, 2 small ones (default), 3 all */

    int telemetry_csv;
    int telemetry_flush_frames;
    int telemetry_census;   /* 1: count every D3D8 device call per frame (observe only) */
    unsigned debug_watch1;  /* [debug] watch1: address for the F6 write watch (0 = off) */
    unsigned debug_watch2;  /* [debug] watch2: second address */
    unsigned debug_exec1;   /* [debug] exec1: function for the F6 call watch (0 = off) */
    unsigned debug_exec2;   /* [debug] exec2: second function */
    int debug_site_hits;    /* [debug] site_hits: 1 = count how often the game reaches each redirected CALL, per rate */
    int debug_crash_log;    /* [debug] crash_log: 1 = log address, registers and return addresses of a crash in the exe */
    int debug_watch_file;   /* [debug] watch_file: 1 = arm the write watch while sh4_60fps_watch.txt exists in the game folder */
    int debug_cam;          /* [debug] cam: 1 = log the third-person camera aim per tick while panning */
    int debug_entities;     /* [debug] entities: 1 = log moving entity slots once a second */
    int debug_dialogue;     /* [debug] dialogue: 1 = log subtitle/message changes (observe only) */
    unsigned debug_trace[4]; /* [debug] trace1..trace4: dwords whose changes are logged */
    wchar_t telemetry_dir[MAX_PATH];   /* empty: use <dll folder>\telemetry */
    int keys[SH4_KEY_COUNT]; /* [keys]: virtual-key codes, 0 = off */

    int file_loaded;      /* 1 when sh4_60fps.ini was read */
    int unknown_keys;     /* count of keys that were not recognised */
} Sh4Config;

void ini_defaults(Sh4Config *config);

/* Returns 1 when the file was read, 0 when it is absent (defaults stay).
 * Problems are logged; they never abort the load. */
int ini_load(const wchar_t *dir, Sh4Config *config);

/* Makes the [keys] of a loaded config the live hotkeys. */
void ini_set_hotkeys(const Sh4Config *config);
/* Virtual-key code of a hotkey (SH4_KEY_*), 0 when it is off. */
int sh4_hotkey(int which);
/* 1 while that hotkey is held; always 0 when it is off. */
int sh4_hotkey_down(int which);
