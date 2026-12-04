"""Shared layout for the tick hunt recorder and report (build 1.0.0.1; docs/re/BINARY-MAP.md)."""
import os
import struct

import numpy as np

FORMAT_VERSION = 1
EXE_NAME = "SILENT HILL 4.exe"

VA_TICK = 0x013DC324        # tick counter, +1 per tick (0x42D1A0)
VA_FPS = 0x005D5248         # simulation rate (30/60)
VA_WORLD = 0x00FD5A90
VA_SCENE = 0x00FD5A94
VA_MENU = 0x0107BF54        # in-game menu, 0 = none
VA_STATE0 = 0x01236D4C      # top-level game state, 6 = in game (state stack entry 0)
VA_STATE_DEPTH = 0x01236D48  # state stack depth; entries at 0x01236D4C[...] (0x555C50)
VA_MENU_REQUEST = 0x0107BF58  # in-game menu request (0x4F9110)
VA_SCENE_FRAME = 0x01076DC0  # cutscene frame float; moves only while a scene plays (scene_lock)

SLOT_BASE = 0x011B6020      # 300 entity slots, stride 0x430 (0x553850)
NSLOT = 300
STRIDE = 0x430
SLOT_DWORDS = STRIDE // 4
CB_DWORD = 0x404 // 4       # update callback
W_FIRST = 0x408 // 4        # slot words +0x408..+0x42C (draw object, state at +0x410, ...)
W_OFFSETS = [0x408 + 4 * i for i in range(10)]

PLAYER_BASE = 0x010A0F20    # player struct (not in the slot table)
PLAYER_DWORDS = 0x1000 // 4
VA_HP = 0x010A0F28
VA_PPOS = 0x010A0F60
VA_PYAW = 0x010A0FA4
# Player row words w[0..9]: five from the player struct, five globals read on their own.
PLAYER_WORDS = [0x010A1134, 0x010A1140, 0x010A12D8, 0x010A1A00, 0x010A0F4C]  # state, block, anim, forward, HP max
EXTRA_WORDS = [0x010834C0, 0x010835D8, 0x010835DC, 0x0107BF60, VA_SCENE_FRAME]  # look-at, input lock,
#                                                                 interaction step, loop fade, scene frame
PLAYER_WORD_NAMES = ["pstate", "pblock", "panim", "forward", "hpmax", "lookat", "ilock", "istep", "fade",
                     "sceneframe"]
PLAYER_SLOT = 0xFFFF

# Entities whose slot does not start with a quaternion and a position: where those are instead (byte
# offsets in the slot), and floats to log in place of the slot words +0x420..+0x42C.
TRACK = {
    0x44ADE0: {"pos": 0x1B0, "heading": 0x170, "floats": [0x190, 0x230, 0x008], "global": 0x010A1348},   # Eileen
}
TRACK_NAMES = ["speed per tick", "speed ramp", "condition", "health"]


def track(arr, sl, read_u32):
    """Fill pos, quat and words 6-9 of the rows of a tracked entity (sl: its slots as uint32)."""
    for cb, t in TRACK.items():
        for i in np.nonzero(arr["cb"] == cb)[0]:
            f = sl[i].view(np.float32)
            arr["pos"][i] = f[t["pos"] // 4: t["pos"] // 4 + 3]
            h = t["heading"] // 4
            yaw = np.arctan2(f[h], f[h + 2])
            arr["quat"][i] = (0.0, np.sin(yaw / 2), 0.0, np.cos(yaw / 2))
            arr["w"][i][6:] = [*(sl[i][o // 4] for o in t["floats"]), read_u32(t["global"])]


F_MENU = 1
F_SCENE = 2
F_NOTGAME = 4

ROW_DTYPE = np.dtype([
    ("t", "<f8"), ("tick", "<u4"), ("fps", "u1"), ("world", "u1"), ("scene", "u1"), ("flags", "u1"),
    ("slot", "<u2"), ("cb", "<u4"), ("w", "<u4", (10,)), ("pos", "<f4", (3,)), ("quat", "<f4", (4,)),
])


def hauntings(rd):
    """Room 302 hauntings (0x010A5100, 15 x 0x40, docs/re/BINARY-MAP.md): play time in ticks, the
    counters, and [index, strength, candle damage, state, age in ticks] of each one that is in use."""
    raw = rd.read(0x010A5100, 15 * 0x40)
    if raw is None:
        return None
    rows = []
    for i in range(15):
        strength, candle, state, age = struct.unpack_from("<ffii", raw, i * 0x40 + 0x20)
        if state:
            rows.append([i, round(strength, 1), round(candle, 1), state, age])
    return {"play": rd.u32(0x00FD5BD0), "faded": rd.u32(0x010A50F4), "cleared": rd.u32(0x010A5620), "h": rows}


def _ok(p):
    return (p >= 0x00400000) & (p < 0x7FFF0000)


def live_mask(cb, slots):
    """A slot is live when its callback and draw object pointer look like pointers (as entlog.py)."""
    dr = slots[:, W_FIRST]
    return _ok(cb) & _ok(dr)


def vk_code(name):
    name = name.strip().upper()
    if name.startswith("0X"):
        return int(name, 16)
    if name.startswith("F") and name[1:].isdigit():
        return 0x6F + int(name[1:])
    if len(name) == 1:
        return ord(name)
    raise SystemExit("unknown key: " + name)


def repo_root():
    return os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
