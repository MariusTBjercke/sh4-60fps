#include "ini.h"

#include "log.h"
#include "paths.h"
#include "sh4.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *trim(char *text)
{
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') {
        ++text;
    }
    char *end = text + strlen(text);
    while (end > text) {
        char last = end[-1];
        if (last != ' ' && last != '\t' && last != '\r' && last != '\n') {
            break;
        }
        --end;
    }
    *end = '\0';
    return text;
}

static void set_int(int *target, const char *value, int minimum, int maximum,
                    const char *section, const char *key, int line)
{
    char *end = NULL;
    long parsed = strtol(value, &end, 10);
    if (end == value || *end != '\0' || parsed < minimum || parsed > maximum) {
        log_warn("ini: line %d: [%s] %s = %s is not %d..%d, keeping %d",
                 line, section, key, value, minimum, maximum, *target);
        return;
    }
    *target = (int)parsed;
}

static void set_path(wchar_t *target, int capacity, const char *value,
                     const char *section, const char *key, int line)
{
    const char *text = value;
    size_t length = strlen(text);
    int written;

    if (length == 0) {
        target[0] = L'\0';
        return;
    }
    if (length >= 2 && text[0] == '"' && text[length - 1] == '"') {
        ++text;
        length -= 2;
    }

    written = MultiByteToWideChar(CP_ACP, 0, text, (int)length, target, capacity - 1);
    if (written <= 0) {
        target[0] = L'\0';
        log_warn("ini: line %d: [%s] %s cannot be converted to a path, ignored",
                 line, section, key);
        return;
    }
    target[written] = L'\0';
}

/* A virtual-key code: F1..F24, or a number (0x76, 118); 0 = off. */
static int parse_vkey(const char *value, int *out)
{
    char *end = NULL;
    long parsed;
    if ((value[0] == 'F' || value[0] == 'f') && value[1] >= '1' && value[1] <= '9') {
        parsed = strtol(value + 1, &end, 10);
        if (*end != '\0' || parsed < 1 || parsed > 24) {
            return 0;
        }
        *out = VK_F1 + (int)parsed - 1;
        return 1;
    }
    parsed = strtol(value, &end, 0);
    if (end == value || *end != '\0' || parsed < 0 || parsed > 0xFE) {
        return 0;
    }
    *out = (int)parsed;
    return 1;
}

/* Only the rate switch has a key by default; the developer keys are set in [keys]. */
static int g_hotkeys[SH4_KEY_COUNT] = {VK_F7, 0, 0, 0, 0, 0, 0};

void ini_set_hotkeys(const Sh4Config *config)
{
    int i;
    for (i = 0; i < SH4_KEY_COUNT; ++i) {
        g_hotkeys[i] = config->keys[i];
    }
}

int sh4_hotkey(int which)
{
    return which >= 0 && which < SH4_KEY_COUNT ? g_hotkeys[which] : 0;
}

int sh4_hotkey_down(int which)
{
    int vk = sh4_hotkey(which);
    return vk != 0 && (GetAsyncKeyState(vk) & 0x8000) != 0;
}

void ini_defaults(Sh4Config *config)
{
    memset(config, 0, sizeof(*config));
    config->core_enabled = 0;
    config->core_log = 0;
    config->present_fps = 30;
    config->match_dt = 0;
    config->experimental = 0;
    config->fps_global = 30;
    config->legacy_130 = 0;
    config->anim_fps = 30;
    config->window_look = 0;
    config->candle = 0;
    config->load_memory = 0;
    config->tick_fade = 0;
    config->tick_gates = 0;
    config->tick_step_ramp = 0;
    config->tick_fp_bob = 0;
    config->tick_dialogue = 0;
    config->tick_eye = 0;
    config->tick_hp_bar = 0;
    config->tick_turn = 0;
    config->tick_clip_time = 0;
    config->tick_title = 0;
    config->tick_street = 0;
    config->tick_peephole = 0;
    config->tick_move = 0;
    config->tick_knock = 0;
    config->tick_anim_step = 0;
    config->tick_scene_jump = 0;
    config->tick_scene_speed = 0;
    config->tick_dog_motion = 0;
    config->tick_dog_attack = 0;
    config->tick_flame = 0;
    config->tick_ghost_attack = 0;
    config->tick_voice_sync = 0;
    config->tick_wall_attack = 0;
    config->tick_spring = 0;
    config->tick_slug = 0;
    config->tick_giant_head = 0;
    config->tick_enemy_rolls = 0;
    config->tick_crawler = 0;
    config->tick_haunting = 0;
    config->tick_street_spawn = 0;
    config->tick_wanderer = 0;
    config->tick_objects = 0;
    config->tick_effects = 0;
    config->tick_crossfade = 0;
    config->tick_rumble = 0;
    config->tick_approach = 0;
    config->tick_eileen_pose = 0;
    config->tick_dogs = 0;
    config->tick_grab = 0;
    config->tick_medallion = 0;
    config->tick_look_at = 0;
    config->tick_camera = 0;
    config->tick_henry = 0;
    config->tick_walkers = 0;
    config->tick_play_time = 0;
    config->tick_eileen = 0;
    config->tick_screen_fade = 0;
    config->tick_mouse = 0;
    config->input_mouse_look = 0;
    config->input_mouse_sens_x = 100;
    config->input_mouse_sens_y = 100;
    config->input_pan_key = 0;
    config->input_pan_level = 0;
    config->input_pan_range_x = 45;
    config->input_pan_range_y = 25;
    config->input_pan_invert_x = 0;
    config->input_pan_invert_y = 0;
    config->tick_menus = 0;
    config->tick_scene_lock = 0;
    config->osd_rate = 0;
    config->osd_quicksave = 0;
    config->dev_skip_intro = 0;
    config->dev_quicksave_slot = 0;
    config->dev_quicksave_label = 0;
    config->dev_quicksave_menu = 0;
    config->dev_quickload = 0;
    config->interp_camera = 0;
    config->interp_actors = 0;
    config->interp_replay = 0;
    config->interp_blend = 0;
    config->interp_redraw_targets = 2;
    config->telemetry_csv = 0;
    config->telemetry_flush_frames = 600;
    config->telemetry_census = 0;
    config->debug_watch1 = 0;
    config->debug_watch2 = 0;
    config->debug_exec1 = 0;
    config->debug_exec2 = 0;
    config->debug_watch_file = 0;
    config->debug_crash_log = 0;
    config->debug_site_hits = 0;
    config->debug_dialogue = 0;
    config->debug_entities = 0;
    config->debug_cam = 0;
    config->keys[SH4_KEY_RATE] = VK_F7;
    config->keys[SH4_KEY_WATCH] = 0;  /* developer keys: off unless set (F6, F8, F9, F11 before 0.1.0) */
    config->keys[SH4_KEY_REDRAW] = 0;
    config->keys[SH4_KEY_BLEND] = 0;
    config->keys[SH4_KEY_MARK] = 0;
    config->keys[SH4_KEY_REPORT] = 0;
    config->keys[SH4_KEY_QUICKSAVE] = 0;
    config->keys[SH4_KEY_QUICKLOAD] = 0;
}

static void apply_key(Sh4Config *config, const char *section, const char *key,
                      const char *value, int line)
{
    if (_stricmp(section, "core") == 0) {
        if (_stricmp(key, "enabled") == 0) {
            set_int(&config->core_enabled, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "log") == 0) {
            set_int(&config->core_log, value, 0, 2, section, key, line);
            return;
        }
    } else if (_stricmp(section, "time") == 0) {
        if (_stricmp(key, "present_fps") == 0) {
            set_int(&config->present_fps, value, 1, 1000, section, key, line);
            return;
        }
        if (_stricmp(key, "match_dt") == 0) {
            set_int(&config->match_dt, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "experimental") == 0) {
            set_int(&config->experimental, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "fps_global") == 0) {
            set_int(&config->fps_global, value, 30, 60, section, key, line);
            return;
        }
        if (_stricmp(key, "legacy_130") == 0) {
            set_int(&config->legacy_130, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "anim_fps") == 0) {
            set_int(&config->anim_fps, value, 30, 60, section, key, line);
            return;
        }
    } else if (_stricmp(section, "interp") == 0) {
        if (_stricmp(key, "camera") == 0) {
            set_int(&config->interp_camera, value, 0, 2, section, key, line);
            return;
        }
        if (_stricmp(key, "actors") == 0) {
            set_int(&config->interp_actors, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "replay") == 0) {
            set_int(&config->interp_replay, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "blend") == 0) {
            set_int(&config->interp_blend, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "redraw_targets") == 0) {
            set_int(&config->interp_redraw_targets, value, 0, 3, section, key, line);
            return;
        }
    } else if (_stricmp(section, "fixes") == 0) {
        if (_stricmp(key, "candle") == 0) {
            set_int(&config->candle, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "load_memory") == 0) {
            set_int(&config->load_memory, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "window_look") == 0) {
            set_int(&config->window_look, value, 0, 1, section, key, line);
            return;
        }
    } else if (_stricmp(section, "tick") == 0) {
        if (_stricmp(key, "fade") == 0) {
            set_int(&config->tick_fade, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "gates") == 0) {
            set_int(&config->tick_gates, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "step_ramp") == 0) {
            set_int(&config->tick_step_ramp, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "fp_bob") == 0) {
            set_int(&config->tick_fp_bob, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "dialogue") == 0) {
            set_int(&config->tick_dialogue, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "eye") == 0) {
            set_int(&config->tick_eye, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "hp_bar") == 0) {
            set_int(&config->tick_hp_bar, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "turn") == 0) {
            set_int(&config->tick_turn, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "clip_time") == 0) {
            set_int(&config->tick_clip_time, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "title") == 0) {
            set_int(&config->tick_title, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "street") == 0) {
            set_int(&config->tick_street, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "screen_fade") == 0) {
            set_int(&config->tick_screen_fade, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "anim_step") == 0) {
            set_int(&config->tick_anim_step, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "voice_sync") == 0) {
            set_int(&config->tick_voice_sync, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "eileen") == 0) {
            set_int(&config->tick_eileen, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "enemy_rolls") == 0) {
            set_int(&config->tick_enemy_rolls, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "street_spawn") == 0) {
            set_int(&config->tick_street_spawn, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "wanderer") == 0) {
            set_int(&config->tick_wanderer, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "objects") == 0) {
            set_int(&config->tick_objects, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "effects") == 0) {
            set_int(&config->tick_effects, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "crossfade") == 0) {
            set_int(&config->tick_crossfade, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "rumble") == 0) {
            set_int(&config->tick_rumble, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "approach") == 0) {
            set_int(&config->tick_approach, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "dogs") == 0) {
            set_int(&config->tick_dogs, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "grab") == 0) {
            set_int(&config->tick_grab, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "medallion") == 0) {
            set_int(&config->tick_medallion, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "look_at") == 0) {
            set_int(&config->tick_look_at, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "camera") == 0) {
            set_int(&config->tick_camera, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "henry") == 0) {
            set_int(&config->tick_henry, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "walkers") == 0) {
            set_int(&config->tick_walkers, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "play_time") == 0) {
            set_int(&config->tick_play_time, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "eileen_pose") == 0) {
            set_int(&config->tick_eileen_pose, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "haunting") == 0) {
            set_int(&config->tick_haunting, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "crawler") == 0) {
            set_int(&config->tick_crawler, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "giant_head") == 0) {
            set_int(&config->tick_giant_head, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "slug") == 0) {
            set_int(&config->tick_slug, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "spring") == 0) {
            set_int(&config->tick_spring, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "wall_attack") == 0) {
            set_int(&config->tick_wall_attack, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "ghost_attack") == 0) {
            set_int(&config->tick_ghost_attack, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "flame") == 0) {
            set_int(&config->tick_flame, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "dog_attack") == 0) {
            set_int(&config->tick_dog_attack, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "dog_motion") == 0) {
            set_int(&config->tick_dog_motion, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "scene_speed") == 0) {
            set_int(&config->tick_scene_speed, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "scene_jump") == 0) {
            set_int(&config->tick_scene_jump, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "knock") == 0) {
            set_int(&config->tick_knock, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "move") == 0) {
            set_int(&config->tick_move, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "peephole") == 0) {
            set_int(&config->tick_peephole, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "mouse") == 0) {
            set_int(&config->tick_mouse, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "scene_lock") == 0) {
            set_int(&config->tick_scene_lock, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "menus") == 0) {
            set_int(&config->tick_menus, value, 0, 1, section, key, line);
            return;
        }
    } else if (_stricmp(section, "osd") == 0) {
        if (_stricmp(key, "rate") == 0) {
            set_int(&config->osd_rate, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "quicksave") == 0) {
            set_int(&config->osd_quicksave, value, 0, 1, section, key, line);
            return;
        }
    } else if (_stricmp(section, "input") == 0) {
        if (_stricmp(key, "mouse_look") == 0) {
            set_int(&config->input_mouse_look, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "mouse_sens_x") == 0) {
            set_int(&config->input_mouse_sens_x, value, 10, 1000, section, key, line);
            return;
        }
        if (_stricmp(key, "mouse_sens_y") == 0) {
            set_int(&config->input_mouse_sens_y, value, 10, 1000, section, key, line);
            return;
        }
        if (_stricmp(key, "pan_invert_x") == 0) {
            set_int(&config->input_pan_invert_x, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "pan_invert_y") == 0) {
            set_int(&config->input_pan_invert_y, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "pan_level") == 0) {
            set_int(&config->input_pan_level, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "pan_range_x") == 0) {
            set_int(&config->input_pan_range_x, value, 5, 80, section, key, line);
            return;
        }
        if (_stricmp(key, "pan_range_y") == 0) {
            set_int(&config->input_pan_range_y, value, 5, 60, section, key, line);
            return;
        }
        if (_stricmp(key, "pan_key") == 0) {
            if (!parse_vkey(value, &config->input_pan_key)) {
                log_warn("ini: line %d: [%s] %s = %s is not a key (F1..F24 or a virtual-key code "
                         "0..0xFE)", line, section, key, value);
            }
            return;
        }
    } else if (_stricmp(section, "keys") == 0) {
        static const char *const names[SH4_KEY_COUNT] = {"rate_toggle", "watch", "redraw_cycle",
                                                         "blend_cycle", "mark", "report",
                                                         "quicksave", "quickload"};
        int i;
        for (i = 0; i < SH4_KEY_COUNT; ++i) {
            if (_stricmp(key, names[i]) == 0) {
                if (!parse_vkey(value, &config->keys[i])) {
                    log_warn("ini: line %d: [%s] %s = %s is not a key (F1..F24 or a virtual-key "
                             "code 0..0xFE)", line, section, key, value);
                }
                return;
            }
        }
    } else if (_stricmp(section, "dev") == 0) {
        if (_stricmp(key, "quicksave_slot") == 0) {
            set_int(&config->dev_quicksave_slot, value, 0, 30, section, key, line);
            return;
        }
        if (_stricmp(key, "quicksave_label") == 0) {
            set_int(&config->dev_quicksave_label, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "quickload") == 0) {
            set_int(&config->dev_quickload, value, 0, 2, section, key, line);
            return;
        }
        if (_stricmp(key, "quicksave_menu") == 0) {
            set_int(&config->dev_quicksave_menu, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "skip_intro") == 0) {
            set_int(&config->dev_skip_intro, value, 0, 1, section, key, line);
            return;
        }
    } else if (_stricmp(section, "telemetry") == 0) {
        if (_stricmp(key, "csv") == 0) {
            set_int(&config->telemetry_csv, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "flush_frames") == 0) {
            set_int(&config->telemetry_flush_frames, value, 60, 100000, section, key, line);
            return;
        }
        if (_stricmp(key, "census") == 0) {
            set_int(&config->telemetry_census, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "dir") == 0) {
            set_path(config->telemetry_dir, MAX_PATH, value, section, key, line);
            return;
        }
    } else if (_stricmp(section, "debug") == 0) {
        if (_stricmp(key, "dialogue") == 0) {
            set_int(&config->debug_dialogue, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "cam") == 0) {
            set_int(&config->debug_cam, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "entities") == 0) {
            set_int(&config->debug_entities, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "crash_log") == 0) {
            set_int(&config->debug_crash_log, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "site_hits") == 0) {
            set_int(&config->debug_site_hits, value, 0, 1, section, key, line);
            return;
        }
        if (_stricmp(key, "watch_file") == 0) {
            set_int(&config->debug_watch_file, value, 0, 1, section, key, line);
            return;
        }
        if (_strnicmp(key, "trace", 5) == 0 && key[5] >= '1' && key[5] <= '4' && key[6] == 0) {
            char *end = NULL;
            unsigned long parsed = strtoul(value, &end, 0);
            if (end == value || *end != 0) {
                log_warn("ini: line %d: [%s] %s = %s is not an address", line, section, key, value);
                return;
            }
            config->debug_trace[key[5] - '1'] = (unsigned)parsed;
            return;
        }
        if (_stricmp(key, "watch1") == 0 || _stricmp(key, "watch2") == 0 ||
            _stricmp(key, "exec1") == 0 || _stricmp(key, "exec2") == 0) {
            char *end = NULL;
            unsigned long parsed = strtoul(value, &end, 0);
            if (end == value || *end != '\0') {
                log_warn("ini: line %d: [%s] %s = %s is not an address", line, section, key, value);
                return;
            }
            if (_stricmp(key, "watch1") == 0) {
                config->debug_watch1 = (unsigned)parsed;
            } else if (_stricmp(key, "watch2") == 0) {
                config->debug_watch2 = (unsigned)parsed;
            } else if (_stricmp(key, "exec1") == 0) {
                config->debug_exec1 = (unsigned)parsed;
            } else {
                config->debug_exec2 = (unsigned)parsed;
            }
            return;
        }
    }

    ++config->unknown_keys;
    log_warn("ini: line %d: unknown key [%s] %s, ignored", line, section, key);
}

int ini_load(const wchar_t *dir, Sh4Config *config)
{
    wchar_t path[MAX_PATH];
    FILE *file = NULL;
    char line[512];
    char section[32] = "";
    int number = 0;

    if (!sh4_path_join(path, dir, SH4_INI_NAME)) {
        return 0;
    }
    if (_wfopen_s(&file, path, L"r") != 0 || file == NULL) {
        log_line(0, "ini: %ls not found, defaults", SH4_INI_NAME);
        return 0;
    }

    log_line(0, "ini: %ls", SH4_INI_NAME);
    while (fgets(line, sizeof(line), file) != NULL) {
        ++number;

        char *comment = strpbrk(line, ";#");
        if (comment != NULL) {
            *comment = '\0';
        }

        char *text = trim(line);
        if (*text == '\0') {
            continue;
        }

        if (*text == '[') {
            char *close = strchr(text + 1, ']');
            if (close == NULL) {
                log_warn("ini: line %d: unterminated section header, ignored", number);
                section[0] = '\0';
                continue;
            }
            *close = '\0';
            _snprintf_s(section, sizeof(section), _TRUNCATE, "%s", trim(text + 1));
            continue;
        }

        char *equals = strchr(text, '=');
        if (equals == NULL) {
            log_warn("ini: line %d: no '=', ignored", number);
            continue;
        }
        *equals = '\0';
        char *key = trim(text);
        char *value = trim(equals + 1);

        if (section[0] == '\0') {
            log_warn("ini: line %d: key %s before any [section], ignored", number, key);
            continue;
        }
        apply_key(config, section, key, value, number);
    }

    fclose(file);
    config->file_loaded = 1;
    return 1;
}
