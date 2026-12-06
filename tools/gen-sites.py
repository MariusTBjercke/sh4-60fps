#!/usr/bin/env python3
"""Generate src/sites.h from data/sites.json.

The table is the only copy of the bytes in source form: nothing under src/ may
contain a hand-written patch byte (AGENTS.md, docs/architecture/DLL.md).

Fails (exit 1) when data/sites.json is internally inconsistent, so a broken
table cannot reach the compiler:

  * a site's width does not equal its original and patched byte counts,
  * width is not 1..8,
  * the section is not .text, .rdata or .data,
  * the knob is not one of the declared SH4_KNOB_* values,
  * va is not image_base + rva,
  * two sites share an id,
  * the game block lacks exe_name, size or a 64-hex sha256.

Usage: python tools/gen-sites.py [--check]
  --check  regenerate in memory and compare with src/sites.h; do not write.
"""

from __future__ import annotations

import hashlib
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "data" / "sites.json"
OUT = ROOT / "src" / "sites.h"
MAX_WIDTH = 8
SECTIONS = {".text": "SH4_SECTION_TEXT", ".rdata": "SH4_SECTION_RDATA", ".data": "SH4_SECTION_DATA"}
KNOBS = {
    "present_fps": "SH4_KNOB_PRESENT_FPS",
    "fps_global": "SH4_KNOB_FPS_GLOBAL",
    "legacy_130": "SH4_KNOB_LEGACY_130",
    "anim_fps": "SH4_KNOB_ANIM_FPS",
    "window_look": "SH4_KNOB_WINDOW_LOOK",
    "tick_fade": "SH4_KNOB_TICK_FADE",
    "tick_gates": "SH4_KNOB_TICK_GATES",
    "tick_step_ramp": "SH4_KNOB_TICK_STEP_RAMP",
    "tick_fp_bob": "SH4_KNOB_TICK_FP_BOB",
    "interp_camera": "SH4_KNOB_INTERP_CAMERA",
    "dev_skip_intro": "SH4_KNOB_DEV_SKIP_INTRO",
    "tick_dialogue": "SH4_KNOB_TICK_DIALOGUE",
    "tick_eye": "SH4_KNOB_TICK_EYE",
    "tick_hp_bar": "SH4_KNOB_TICK_HP_BAR",
    "tick_turn": "SH4_KNOB_TICK_TURN",
    "tick_clip_time": "SH4_KNOB_TICK_CLIP_TIME",
    "tick_title": "SH4_KNOB_TICK_TITLE",
    "tick_street": "SH4_KNOB_TICK_STREET",
    "tick_peephole": "SH4_KNOB_TICK_PEEPHOLE",
    "tick_mouse": "SH4_KNOB_TICK_MOUSE",
    "input_mouse_look": "SH4_KNOB_INPUT_MOUSE_LOOK",
    "input_mouse_pan": "SH4_KNOB_INPUT_MOUSE_PAN",
    "input_pan_level": "SH4_KNOB_INPUT_PAN_LEVEL",
    "tick_move": "SH4_KNOB_TICK_MOVE",
    "tick_knock": "SH4_KNOB_TICK_KNOCK",
    "tick_anim_step": "SH4_KNOB_TICK_ANIM_STEP",
    "tick_screen_fade": "SH4_KNOB_TICK_SCREEN_FADE",
    "tick_scene_jump": "SH4_KNOB_TICK_SCENE_JUMP",
    "tick_scene_speed": "SH4_KNOB_TICK_SCENE_SPEED",
    "tick_dog_motion": "SH4_KNOB_TICK_DOG_MOTION",
    "tick_dog_attack": "SH4_KNOB_TICK_DOG_ATTACK",
    "candle": "SH4_KNOB_CANDLE",
    "dev_quicksave_label": "SH4_KNOB_DEV_QUICKSAVE_LABEL",
    "tick_flame": "SH4_KNOB_TICK_FLAME",
    "tick_ghost_attack": "SH4_KNOB_TICK_GHOST_ATTACK",
    "tick_voice_sync": "SH4_KNOB_TICK_VOICE_SYNC",
    "tick_wall_attack": "SH4_KNOB_TICK_WALL_ATTACK",
    "tick_spring": "SH4_KNOB_TICK_SPRING",
    "tick_slug": "SH4_KNOB_TICK_SLUG",
    "dev_quickload": "SH4_KNOB_DEV_QUICKLOAD",
    "load_memory": "SH4_KNOB_LOAD_MEMORY",
    "tick_giant_head": "SH4_KNOB_TICK_GIANT_HEAD",
    "tick_eileen": "SH4_KNOB_TICK_EILEEN",
    "tick_enemy_rolls": "SH4_KNOB_TICK_ENEMY_ROLLS",
    "tick_crawler": "SH4_KNOB_TICK_CRAWLER",
    "tick_haunting": "SH4_KNOB_TICK_HAUNTING",
    "tick_street_spawn": "SH4_KNOB_TICK_STREET_SPAWN",
    "tick_wanderer": "SH4_KNOB_TICK_WANDERER",
    "tick_objects": "SH4_KNOB_TICK_OBJECTS",
    "tick_effects": "SH4_KNOB_TICK_EFFECTS",
    "tick_crossfade": "SH4_KNOB_TICK_CROSSFADE",
    "tick_rumble": "SH4_KNOB_TICK_RUMBLE",
    "tick_approach": "SH4_KNOB_TICK_APPROACH",
    "tick_eileen_pose": "SH4_KNOB_TICK_EILEEN_POSE",
    "tick_dogs": "SH4_KNOB_TICK_DOGS",
    "tick_grab": "SH4_KNOB_TICK_GRAB",
    "tick_medallion": "SH4_KNOB_TICK_MEDALLION",
    "tick_look_at": "SH4_KNOB_TICK_LOOK_AT",
    "tick_camera": "SH4_KNOB_TICK_CAMERA",
    "tick_henry": "SH4_KNOB_TICK_HENRY",
    "tick_walkers": "SH4_KNOB_TICK_WALKERS",
    "tick_play_time": "SH4_KNOB_TICK_PLAY_TIME",
}
KNOB_ENUM = (
    "typedef enum Sh4Knob {\n"
    "    SH4_KNOB_NONE = 0,\n"
    "    SH4_KNOB_PRESENT_FPS = 1,\n"
    "    SH4_KNOB_FPS_GLOBAL = 2,\n"
    "    SH4_KNOB_LEGACY_130 = 3,\n"
    "    SH4_KNOB_ANIM_FPS = 4,\n"
    "    SH4_KNOB_WINDOW_LOOK = 5,\n"
    "    SH4_KNOB_TICK_FADE = 6,\n"
    "    SH4_KNOB_TICK_GATES = 7,\n"
    "    SH4_KNOB_INTERP_CAMERA = 8,\n"
    "    SH4_KNOB_TICK_STEP_RAMP = 9,\n"
    "    SH4_KNOB_TICK_FP_BOB = 10,\n"
    "    SH4_KNOB_DEV_SKIP_INTRO = 11,\n"
    "    SH4_KNOB_TICK_DIALOGUE = 12,\n"
    "    SH4_KNOB_TICK_EYE = 13,\n"
    "    SH4_KNOB_TICK_HP_BAR = 14,\n"
    "    SH4_KNOB_TICK_TURN = 15,\n"
    "    SH4_KNOB_TICK_CLIP_TIME = 16,\n"
    "    SH4_KNOB_TICK_TITLE = 17,\n"
    "    SH4_KNOB_TICK_STREET = 18,\n"
    "    SH4_KNOB_TICK_PEEPHOLE = 19,\n"
    "    SH4_KNOB_TICK_MOUSE = 20,\n"
    "    SH4_KNOB_INPUT_MOUSE_LOOK = 21,\n"
    "    SH4_KNOB_INPUT_MOUSE_PAN = 22,\n"
    "    SH4_KNOB_INPUT_PAN_LEVEL = 23,\n"
    "    SH4_KNOB_TICK_MOVE = 24,\n"
    "    SH4_KNOB_TICK_KNOCK = 25,\n"
    "    SH4_KNOB_TICK_ANIM_STEP = 26,\n"
    "    SH4_KNOB_TICK_SCREEN_FADE = 27,\n"
    "    SH4_KNOB_TICK_SCENE_JUMP = 28,\n"
    "    SH4_KNOB_TICK_SCENE_SPEED = 29,\n"
    "    SH4_KNOB_TICK_DOG_MOTION = 30,\n"
    "    SH4_KNOB_TICK_DOG_ATTACK = 31,\n"
    "    SH4_KNOB_CANDLE = 32,\n"
    "    SH4_KNOB_DEV_QUICKSAVE_LABEL = 33,\n"
    "    SH4_KNOB_TICK_FLAME = 34,\n"
    "    SH4_KNOB_TICK_GHOST_ATTACK = 35,\n"
    "    SH4_KNOB_TICK_VOICE_SYNC = 36,\n"
    "    SH4_KNOB_TICK_WALL_ATTACK = 37,\n"
    "    SH4_KNOB_TICK_SPRING = 38,\n"
    "    SH4_KNOB_TICK_SLUG = 39,\n"
    "    SH4_KNOB_DEV_QUICKLOAD = 40,\n"
    "    SH4_KNOB_LOAD_MEMORY = 41,\n"
    "    SH4_KNOB_TICK_GIANT_HEAD = 42,\n"
    "    SH4_KNOB_TICK_EILEEN = 43,\n"
    "    SH4_KNOB_TICK_ENEMY_ROLLS = 44,\n"
    "    SH4_KNOB_TICK_CRAWLER = 45,\n"
    "    SH4_KNOB_TICK_HAUNTING = 46,\n"
    "    SH4_KNOB_TICK_STREET_SPAWN = 47,\n"
    "    SH4_KNOB_TICK_WANDERER = 48,\n"
    "    SH4_KNOB_TICK_OBJECTS = 49,\n"
    "    SH4_KNOB_TICK_EFFECTS = 50,\n"
    "    SH4_KNOB_TICK_CROSSFADE = 51,\n"
    "    SH4_KNOB_TICK_RUMBLE = 52,\n"
    "    SH4_KNOB_TICK_APPROACH = 53,\n"
    "    SH4_KNOB_TICK_EILEEN_POSE = 54,\n"
    "    SH4_KNOB_TICK_DOGS = 55,\n"
    "    SH4_KNOB_TICK_GRAB = 56,\n"
    "    SH4_KNOB_TICK_MEDALLION = 57,\n"
    "    SH4_KNOB_TICK_LOOK_AT = 58,\n"
    "    SH4_KNOB_TICK_CAMERA = 59,\n"
    "    SH4_KNOB_TICK_HENRY = 60,\n"
    "    SH4_KNOB_TICK_WALKERS = 61,\n"
    "    SH4_KNOB_TICK_PLAY_TIME = 62,\n"
    "    SH4_KNOB_COUNT = 63\n"
    "} Sh4Knob;\n"
)
# A site with "dll_operand" gets its 4 patched bytes from the DLL at start-up,
# computed from the tick rate (rate-parametric, docs/plans/handoff-prompt.md):
# the address of a DLL-owned float (*_step), an immediate (*_wrap), or the
# rel32 of a CALL redirected to a DLL function (*_call). Its
# "patched" bytes in data/sites.json are a placeholder 00 00 00 00.
OPERANDS = {
    "eye_pulse_step": "SH4_OPERAND_EYE_PULSE_STEP",
    "hp_status_wrap": "SH4_OPERAND_HP_STATUS_WRAP",
    "hp_status_step": "SH4_OPERAND_HP_STATUS_STEP",
    "hp_low_wrap": "SH4_OPERAND_HP_LOW_WRAP",
    "hp_low_step": "SH4_OPERAND_HP_LOW_STEP",
    "hp_mid_wrap": "SH4_OPERAND_HP_MID_WRAP",
    "hp_mid_step": "SH4_OPERAND_HP_MID_STEP",
    "turn_step_15": "SH4_OPERAND_TURN_STEP_15",
    "turn_step_30": "SH4_OPERAND_TURN_STEP_30",
    "clip_seconds_call": "SH4_OPERAND_CLIP_SECONDS_CALL",
    "clip_fps_call": "SH4_OPERAND_CLIP_FPS_CALL",
    "knock_width_call": "SH4_OPERAND_KNOCK_WIDTH_CALL",
    "knock_shown": "SH4_OPERAND_KNOCK_SHOWN",
    "anim_base": "SH4_OPERAND_ANIM_BASE",
    "anim_pre_call": "SH4_OPERAND_ANIM_PRE_CALL",
    "anim_step_call": "SH4_OPERAND_ANIM_STEP_CALL",
    "anim_add_call": "SH4_OPERAND_ANIM_ADD_CALL",
    "fade_speed_call": "SH4_OPERAND_FADE_SPEED_CALL",
    "fade_step_call": "SH4_OPERAND_FADE_STEP_CALL",
    "move_gate_09": "SH4_OPERAND_MOVE_GATE_09",
    "move_gate_02": "SH4_OPERAND_MOVE_GATE_02",
    "stance_step": "SH4_OPERAND_STANCE_STEP",
    "title_pulse_step": "SH4_OPERAND_TITLE_PULSE_STEP",
    "title_fade_in": "SH4_OPERAND_TITLE_FADE_IN",
    "title_fade_fast": "SH4_OPERAND_TITLE_FADE_FAST",
    "title_particle_call": "SH4_OPERAND_TITLE_PARTICLE_CALL",
    "title_particle_life_call": "SH4_OPERAND_TITLE_PARTICLE_LIFE_CALL",
    "street_ped_callback": "SH4_OPERAND_STREET_PED_CALLBACK",
    "street_car_callback": "SH4_OPERAND_STREET_CAR_CALLBACK",
    "peep_gain": "SH4_OPERAND_PEEP_GAIN",
    "peep_gain_v": "SH4_OPERAND_PEEP_GAIN_V",
    "peep_decay": "SH4_OPERAND_PEEP_DECAY",
    "mouse_scale": "SH4_OPERAND_MOUSE_SCALE",
    "mouse_scale_neg": "SH4_OPERAND_MOUSE_SCALE_NEG",
    "fp_pitch_step": "SH4_OPERAND_FP_PITCH_STEP",
    "fp_look_input_call": "SH4_OPERAND_FP_LOOK_INPUT_CALL",
    "cam_pan_x_call": "SH4_OPERAND_CAM_PAN_X_CALL",
    "cam_pan_y_call": "SH4_OPERAND_CAM_PAN_Y_CALL",
    "cam_pan_x_call_b": "SH4_OPERAND_CAM_PAN_X_CALL_B",
    "cam_pan_y_call_b": "SH4_OPERAND_CAM_PAN_Y_CALL_B",
    "cam_level_call": "SH4_OPERAND_CAM_LEVEL_CALL",
    "cam_level_call_b": "SH4_OPERAND_CAM_LEVEL_CALL_B",
    "scene_lerp_call": "SH4_OPERAND_SCENE_LERP_CALL",
    "scene_slerp_call": "SH4_OPERAND_SCENE_SLERP_CALL",
    "scene_step": "SH4_OPERAND_SCENE_STEP",
    "motion_step": "SH4_OPERAND_MOTION_STEP",
    "candle_frame_call": "SH4_OPERAND_CANDLE_FRAME_CALL",
    "quicksave_label_call": "SH4_OPERAND_QUICKSAVE_LABEL_CALL",
    "quickload_confirm_call": "SH4_OPERAND_QUICKLOAD_CONFIRM_CALL",
    "load_node_pool_call": "SH4_OPERAND_LOAD_NODE_POOL_CALL",
    "load_link_pool_call": "SH4_OPERAND_LOAD_LINK_POOL_CALL",
    "flame_candle_call": "SH4_OPERAND_FLAME_CANDLE_CALL",
    "flame_scene_call": "SH4_OPERAND_FLAME_SCENE_CALL",
    "ghost_roll_call": "SH4_OPERAND_GHOST_ROLL_CALL",
    "voice_position_call": "SH4_OPERAND_VOICE_POSITION_CALL",
    "flame_entity_jmp": "SH4_OPERAND_FLAME_ENTITY_JMP",
    "scene_slerp16_call": "SH4_OPERAND_SCENE_SLERP16_CALL",
    "spring_entry_jmp": "SH4_OPERAND_SPRING_ENTRY_JMP",
    "spring_decay": "SH4_OPERAND_SPRING_DECAY",
    "spring_follow": "SH4_OPERAND_SPRING_FOLLOW",
    "slug_ramp": "SH4_OPERAND_SLUG_RAMP",
    "slug_tail_call": "SH4_OPERAND_SLUG_TAIL_CALL",
    "slug_turn_call": "SH4_OPERAND_SLUG_TURN_CALL",
    "giant_head_jmp": "SH4_OPERAND_GIANT_HEAD_JMP",
    "eileen_entry_jmp": "SH4_OPERAND_EILEEN_ENTRY_JMP",
    "eileen_health_call": "SH4_OPERAND_EILEEN_HEALTH_CALL",
    "eileen_move_call": "SH4_OPERAND_EILEEN_MOVE_CALL",
    "enemy_roll_mid_call": "SH4_OPERAND_ENEMY_ROLL_MID_CALL",
    "crawler_follow_call": "SH4_OPERAND_CRAWLER_FOLLOW_CALL",
    "haunting_age_call": "SH4_OPERAND_HAUNTING_AGE_CALL",
    "haunting_away_call": "SH4_OPERAND_HAUNTING_AWAY_CALL",
    "haunting_hop_jmp": "SH4_OPERAND_HAUNTING_HOP_JMP",
    "haunting_rand_call": "SH4_OPERAND_HAUNTING_RAND_CALL",
    "haunting_tv_rand_call": "SH4_OPERAND_HAUNTING_TV_RAND_CALL",
    "haunting_phone_jmp": "SH4_OPERAND_HAUNTING_PHONE_JMP",
    "haunting_dolls_jmp": "SH4_OPERAND_HAUNTING_DOLLS_JMP",
    "haunting_clock_jmp": "SH4_OPERAND_HAUNTING_CLOCK_JMP",
    "haunting_sofa_jmp": "SH4_OPERAND_HAUNTING_SOFA_JMP",
    "wanderer_call": "SH4_OPERAND_WANDERER_CALL",
    "lift_open_call": "SH4_OPERAND_LIFT_OPEN_CALL",
    "lift_close_call": "SH4_OPERAND_LIFT_CLOSE_CALL",
    "drift_call": "SH4_OPERAND_DRIFT_CALL",
    "turn_limit_call": "SH4_OPERAND_TURN_LIMIT_CALL",
    "blink_jmp": "SH4_OPERAND_BLINK_JMP",
    "shake_a_call": "SH4_OPERAND_SHAKE_A_CALL",
    "shake_b_call": "SH4_OPERAND_SHAKE_B_CALL",
    "shake_c_call": "SH4_OPERAND_SHAKE_C_CALL",
    "event_fade_call": "SH4_OPERAND_EVENT_FADE_CALL",
    "eye_close_call": "SH4_OPERAND_EYE_CLOSE_CALL",
    "overlay_grow_call": "SH4_OPERAND_OVERLAY_GROW_CALL",
    "overlay_shrink_call": "SH4_OPERAND_OVERLAY_SHRINK_CALL",
    "rumble_call": "SH4_OPERAND_RUMBLE_CALL",
    "slerp_20_call": "SH4_OPERAND_SLERP_20_CALL",
    "water_wheel_call": "SH4_OPERAND_WATER_WHEEL_CALL",
    "street_car_spawn_callback": "SH4_OPERAND_STREET_CAR_SPAWN_CALLBACK",
    "street_ped_spawn_callback": "SH4_OPERAND_STREET_PED_SPAWN_CALLBACK",
    "passer_callback": "SH4_OPERAND_PASSER_CALLBACK",
    "rumble_list_callback": "SH4_OPERAND_RUMBLE_LIST_CALLBACK",
    "spin_step": "SH4_OPERAND_SPIN_STEP",
    "fadeout_step": "SH4_OPERAND_FADEOUT_STEP",
    "slide_step": "SH4_OPERAND_SLIDE_STEP",
    "sway_phase_step": "SH4_OPERAND_SWAY_PHASE_STEP",
    "sway_turn_step": "SH4_OPERAND_SWAY_TURN_STEP",
    "overlay_phase_a": "SH4_OPERAND_OVERLAY_PHASE_A",
    "overlay_phase_b": "SH4_OPERAND_OVERLAY_PHASE_B",
    "turn_ramp": "SH4_OPERAND_TURN_RAMP",
    "foot_weight_30": "SH4_OPERAND_FOOT_WEIGHT_30",
    "foot_weight_20": "SH4_OPERAND_FOOT_WEIGHT_20",
    "foot_step": "SH4_OPERAND_FOOT_STEP",
    "ease_20": "SH4_OPERAND_EASE_20",
    "rate_float": "SH4_OPERAND_RATE_FLOAT",
    "flame_follow": "SH4_OPERAND_FLAME_FOLLOW",
    "flame_tail_30": "SH4_OPERAND_FLAME_TAIL_30",
    "flame_tail_35": "SH4_OPERAND_FLAME_TAIL_35",
    "flame_tail_40": "SH4_OPERAND_FLAME_TAIL_40",
    "rand_slow_call": "SH4_OPERAND_RAND_SLOW_CALL",
    "contact_count_call": "SH4_OPERAND_CONTACT_COUNT_CALL",
    "dog_turn_jmp": "SH4_OPERAND_DOG_TURN_JMP",
    "dog_weave_run": "SH4_OPERAND_DOG_WEAVE_RUN",
    "dog_weave_walk": "SH4_OPERAND_DOG_WEAVE_WALK",
    "dog_stuck_double": "SH4_OPERAND_DOG_STUCK_DOUBLE",
    "dog_head": "SH4_OPERAND_DOG_HEAD",
    "dog_head_neg": "SH4_OPERAND_DOG_HEAD_NEG",
    "dog_step_sound_call": "SH4_OPERAND_DOG_STEP_SOUND_CALL",
    "medallion_floor": "SH4_OPERAND_MEDALLION_FLOOR",
    "medallion_floor_imm": "SH4_OPERAND_MEDALLION_FLOOR_IMM",
    "ease_10": "SH4_OPERAND_EASE_10",
    "idle_ticks": "SH4_OPERAND_IDLE_TICKS",
    "breath_decay": "SH4_OPERAND_BREATH_DECAY",
    "head_keep": "SH4_OPERAND_HEAD_KEEP",
    "head_share": "SH4_OPERAND_HEAD_SHARE",
    "gun_flash_call": "SH4_OPERAND_GUN_FLASH_CALL",
    "walter_flash_call": "SH4_OPERAND_WALTER_FLASH_CALL",
    "follower_tick_call": "SH4_OPERAND_FOLLOWER_TICK_CALL",
    "finale_tick_call": "SH4_OPERAND_FINALE_TICK_CALL",
    "parts_turn_double": "SH4_OPERAND_PARTS_TURN_DOUBLE",
    "filter_step_call": "SH4_OPERAND_FILTER_STEP_CALL",
    "figure_fade": "SH4_OPERAND_FIGURE_FADE",
    "smoke_fade": "SH4_OPERAND_SMOKE_FADE",
    "fade_set_call": "SH4_OPERAND_FADE_SET_CALL",
    "play_rate_call": "SH4_OPERAND_PLAY_RATE_CALL",
}
OPERAND_ENUM = (
    "typedef enum Sh4Operand {\n"
    "    SH4_OPERAND_NONE = 0,\n"
    + "".join(f"    {name} = {i},\n" for i, name in enumerate(OPERANDS.values(), start=1))
    + f"    SH4_OPERAND_COUNT = {len(OPERANDS) + 1}\n"
    "} Sh4Operand;\n"
)
ID_RE = re.compile(r"^[a-z0-9][a-z0-9-]*$")


def die(message: str) -> None:
    print(f"gen-sites: {message}", file=sys.stderr)
    sys.exit(1)


def parse_hex_bytes(text: str, where: str) -> bytes:
    try:
        return bytes(int(part, 16) for part in text.replace(",", " ").split())
    except ValueError:
        die(f"{where}: not a hex byte string: {text!r}")


def parse_int(value: str, where: str) -> int:
    try:
        return int(value, 0)
    except (TypeError, ValueError):
        die(f"{where}: not an integer: {value!r}")


def byte_array(data: bytes) -> str:
    values = ", ".join(f"0x{value:02X}" for value in data)
    return f"{{ {values} }}"


def render(table: dict) -> str:
    game = table.get("game", {})
    exe_name = game.get("exe_name")
    exe_size = game.get("size")
    exe_sha = (game.get("sha256") or "").lower()
    image_base = parse_int(game.get("image_base", "0x0"), "game.image_base")

    if not isinstance(exe_name, str) or not exe_name:
        die("game.exe_name is missing")
    if not isinstance(exe_size, int) or exe_size <= 0:
        die("game.size is missing or not a positive integer")
    if not re.fullmatch(r"[0-9a-f]{64}", exe_sha):
        die("game.sha256 is not a 64-character lowercase hex digest")

    sites = table.get("sites")
    if not isinstance(sites, list) or not sites:
        die("sites[] is empty")

    seen: set[str] = set()
    entries: list[str] = []
    for index, site in enumerate(sites):
        where = f"sites[{index}]"
        site_id = site.get("id")
        if not isinstance(site_id, str) or not ID_RE.fullmatch(site_id):
            die(f"{where}: id must match {ID_RE.pattern}: {site_id!r}")
        if site_id in seen:
            die(f"{where}: duplicate id {site_id!r}")
        seen.add(site_id)

        section = site.get("section")
        if section not in SECTIONS:
            die(f"{site_id}: unsupported section {section!r}")

        knob = site.get("knob")
        if knob not in KNOBS:
            die(f"{site_id}: knob must be one of {sorted(KNOBS)}; see docs/plans/items/03-time-base-knobs.md")

        rva = parse_int(site.get("rva"), f"{site_id}.rva")
        va = parse_int(site.get("va"), f"{site_id}.va")
        if va != image_base + rva:
            die(f"{site_id}: va 0x{va:X} is not image_base 0x{image_base:X} + rva 0x{rva:X}")

        width = site.get("width")
        if not isinstance(width, int) or not 1 <= width <= MAX_WIDTH:
            die(f"{site_id}: width must be 1..{MAX_WIDTH}")
        original = parse_hex_bytes(site.get("original", ""), f"{site_id}.original")
        patched = parse_hex_bytes(site.get("patched", ""), f"{site_id}.patched")
        if len(original) != width:
            die(f"{site_id}: original has {len(original)} bytes, width is {width}")
        if len(patched) != width:
            die(f"{site_id}: patched has {len(patched)} bytes, width is {width}")
        operand = site.get("dll_operand")
        if operand is None:
            operand_enum = "SH4_OPERAND_NONE"
        else:
            if operand not in OPERANDS:
                die(f"{site_id}: dll_operand must be one of {sorted(OPERANDS)}")
            if width != 4 or patched != b"\x00\x00\x00\x00":
                die(f"{site_id}: a dll_operand site is 4 bytes wide with patched 00 00 00 00")
            operand_enum = OPERANDS[operand]

        entries.append(
            "    {\n"
            f'        "{site_id}",\n'
            f"        0x{rva:08X}u,\n"
            f"        0x{va:08X}u,\n"
            f"        {byte_array(original)},\n"
            f"        {byte_array(patched)},\n"
            f"        {width},\n"
            f"        {SECTIONS[section]},\n"
            f"        {KNOBS[knob]},\n"
            f"        {operand_enum},\n"
            "        0\n"
            "    },"
        )

    source_sha = hashlib.sha256(DATA.read_bytes()).hexdigest()
    return (
        "/* Generated by tools/gen-sites.py from data/sites.json. Do not edit. */\n"
        f"/* source sha256: {source_sha} */\n"
        "\n"
        "#ifndef SH4_SITES_H\n"
        "#define SH4_SITES_H\n"
        "\n"
        "#include <stdint.h>\n"
        "\n"
        f"#define SH4_IMAGE_BASE 0x{image_base:08X}u\n"
        f'#define SH4_EXE_NAME L"{exe_name}"\n'
        f"#define SH4_EXE_SIZE {exe_size}u\n"
        f'#define SH4_EXE_SHA256 "{exe_sha}"\n'
        f"#define SH4_SITE_MAX_WIDTH {MAX_WIDTH}\n"
        "\n"
        "typedef enum Sh4Section {\n"
        "    SH4_SECTION_TEXT = 0,\n"
        "    SH4_SECTION_RDATA = 1,\n"
        "    SH4_SECTION_DATA = 2\n"
        "} Sh4Section;\n"
        "\n"
        + KNOB_ENUM
        + "\n"
        + OPERAND_ENUM
        + "\n"
        "typedef struct Sh4Site {\n"
        "    const char *id;\n"
        "    uint32_t rva;\n"
        "    uint32_t va;\n"
        "    uint8_t original[SH4_SITE_MAX_WIDTH];\n"
        "    uint8_t patched[SH4_SITE_MAX_WIDTH];\n"
        "    uint8_t width;\n"
        "    uint8_t section;\n"
        "    uint8_t knob;\n"
        "    uint8_t operand;\n"
        "    uint8_t enabled;\n"
        "} Sh4Site;\n"
        "\n"
        "static const Sh4Site kSh4Sites[] = {\n"
        + "\n".join(entries)
        + "\n"
        "};\n"
        "\n"
        "#define SH4_SITE_COUNT ((int)(sizeof(kSh4Sites) / sizeof(kSh4Sites[0])))\n"
        "\n"
        "#endif /* SH4_SITES_H */\n"
    )


def main() -> int:
    check = "--check" in sys.argv[1:]
    try:
        table = json.loads(DATA.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        die(f"cannot read {DATA}: {exc}")

    header = render(table)

    if check:
        if not OUT.is_file() or OUT.read_text(encoding="utf-8") != header:
            die("src/sites.h is stale; run python tools/gen-sites.py")
        print("gen-sites: src/sites.h is up to date")
    else:
        OUT.write_text(header, encoding="utf-8", newline="\n")
        print(f"gen-sites: wrote {OUT.relative_to(ROOT)} ({len(table['sites'])} sites)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
