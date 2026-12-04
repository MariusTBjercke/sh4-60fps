"""Tick hunt recorder: logs every entity slot and the player once per game tick, observe only.

Run it before or after starting the game; it waits for SILENT HILL 4.exe and stops when the game
exits (or on Ctrl+C). It only reads memory: it never writes to the game and never sends keys.

Output, in local/hunt/<yyyy-mm-dd>_<hhmmss>/:
  events.bin.gz  per tick, one row per live slot plus one player row (dtype in common.py)
  fields.npz     per entity type, rate and scene: how often each dword of the slot changes
  marks.json     the moments the owner pressed the mark key
  meta.json      start/end, counts, exe and ini hashes
  sh4_60fps.ini  copy of the installed ini (which keys were on)

Usage: python -I tools\\tickhunt\\record.py [--mark-key F11] [--out DIR] [--max-hours 6]
See docs/architecture/TICK-HUNT.md.
"""
import argparse
import ctypes
import gzip
import hashlib
import json
import os
import shutil
import struct
import sys
import time
from ctypes import wintypes as w

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
psapi = ctypes.WinDLL("psapi")
user32 = ctypes.WinDLL("user32")
winmm = ctypes.WinDLL("winmm")
k32.OpenProcess.restype = w.HANDLE
k32.ReadProcessMemory.argtypes = [w.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t,
                                  ctypes.POINTER(ctypes.c_size_t)]

PROCESS_READ = 0x0010 | 0x1000 | 0x00100000   # VM_READ | QUERY_LIMITED_INFORMATION | SYNCHRONIZE


def find_pid(name):
    arr = (w.DWORD * 4096)()
    needed = w.DWORD()
    psapi.EnumProcesses(arr, ctypes.sizeof(arr), ctypes.byref(needed))
    for pid in arr[: needed.value // 4]:
        h = k32.OpenProcess(0x1000, False, pid)
        if not h:
            continue
        buf = ctypes.create_unicode_buffer(260)
        size = w.DWORD(260)
        k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(size))
        k32.CloseHandle(h)
        if os.path.basename(buf.value).lower() == name.lower():
            return pid, buf.value
    return None, None


class Reader:
    def __init__(self, h):
        self.h = h
        self.got = ctypes.c_size_t()

    def read(self, addr, n):
        b = ctypes.create_string_buffer(n)
        if not k32.ReadProcessMemory(self.h, ctypes.c_void_p(addr), b, n, ctypes.byref(self.got)):
            return None
        return b.raw

    def u32(self, addr):
        r = self.read(addr, 4)
        return struct.unpack("<I", r)[0] if r else 0


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


class FieldStats:
    """Per (world, scene, cb, fps, flags) key: ticks, and per dword: changes, sum |dfloat|, +1 steps."""

    def __init__(self, width):
        self.width = width
        self.idx = {}
        self.ticks = []
        self.nchg = []
        self.sumabs = []
        self.ninc = []

    def row(self, key):
        i = self.idx.get(key)
        if i is None:
            i = self.idx[key] = len(self.ticks)
            self.ticks.append(0)
            self.nchg.append(np.zeros(self.width, np.int64))
            self.sumabs.append(np.zeros(self.width, np.float64))
            self.ninc.append(np.zeros(self.width, np.int64))
        return i

    def add(self, key, prev_u, cur_u):
        """prev_u, cur_u: (n, width) uint32 of the same slots on two consecutive ticks."""
        i = self.row(key)
        n = prev_u.shape[0]
        self.ticks[i] += n
        diff = cur_u - prev_u                       # wraps as uint32
        self.nchg[i] += (diff != 0).sum(0)
        self.ninc[i] += (diff == 1).sum(0)
        pf = prev_u.view(np.float32)
        cf = cur_u.view(np.float32)
        with np.errstate(invalid="ignore", over="ignore"):
            ok = np.isfinite(pf) & np.isfinite(cf) & (np.abs(pf) < 1e6) & (np.abs(cf) < 1e6)
            d = np.where(ok, np.abs(cf.astype(np.float64) - pf), 0.0)
        self.sumabs[i] += d.sum(0)

    def arrays(self, prefix):
        keys = sorted(self.idx, key=self.idx.get)
        if not keys:
            return {prefix + "keys": np.zeros((0, 5), np.uint32)}
        return {
            prefix + "keys": np.array(keys, np.uint32),
            prefix + "ticks": np.array(self.ticks, np.int64),
            prefix + "nchg": np.stack(self.nchg),
            prefix + "sumabs": np.stack(self.sumabs),
            prefix + "ninc": np.stack(self.ninc),
        }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mark-key", default="F11")
    ap.add_argument("--out", default=None)
    ap.add_argument("--max-hours", type=float, default=6.0)
    ap.add_argument("--quiet", action="store_true", help="no status lines")
    ap.add_argument("--report", action="store_true", help="write report.md when the session ends")
    args = ap.parse_args()

    vk = C.vk_code(args.mark_key)
    root = C.repo_root()
    out_dir = args.out or os.path.join(root, "local", "hunt", time.strftime("%Y-%m-%d_%H%M%S"))
    os.makedirs(out_dir, exist_ok=True)
    print("tickhunt: output", out_dir, flush=True)
    print("tickhunt: waiting for %s (mark key %s). Start the game; this stops by itself when the game exits."
          % (C.EXE_NAME, args.mark_key), flush=True)

    end_at = time.time() + args.max_hours * 3600
    pid = None
    while pid is None:
        pid, exe_path = find_pid(C.EXE_NAME)
        if pid is None:
            if time.time() > end_at:
                return
            time.sleep(1)
    h = k32.OpenProcess(PROCESS_READ, False, pid)
    if not h:
        sys.exit("tickhunt: OpenProcess failed (%d)" % ctypes.get_last_error())
    rd = Reader(h)
    winmm.timeBeginPeriod(1)

    meta = {"version": C.FORMAT_VERSION, "pid": pid, "exe": exe_path, "start": time.time(),
            "mark_key": args.mark_key, "dtype": C.ROW_DTYPE.descr}
    try:
        meta["exe_sha256"] = sha256(exe_path)
    except OSError:
        pass
    ini = os.path.join(os.path.dirname(exe_path), "sh4_60fps.ini")
    if os.path.exists(ini):
        shutil.copyfile(ini, os.path.join(out_dir, "sh4_60fps.ini"))
        meta["ini_sha256"] = sha256(ini)
    dll = os.path.join(os.path.dirname(exe_path), "d3d8.dll")
    if os.path.exists(dll):
        meta["d3d8_sha256"] = sha256(dll)
    print("tickhunt: attached to pid", pid, flush=True)

    ev = gzip.open(os.path.join(out_dir, "events.bin.gz"), "wb", compresslevel=1)
    states = open(os.path.join(out_dir, "states.jsonl"), "w")   # game state stack and menu, on change
    haunt = open(os.path.join(out_dir, "hauntings.jsonl"), "w")  # room 302 hauntings, once a second there
    last_haunt = 0.0
    prev_stack = None
    slot_stats = FieldStats(C.SLOT_DWORDS)
    player_stats = FieldStats(C.PLAYER_DWORDS)
    marks = []
    rows = []
    last_tick = None
    prev_slots = None          # (300, SLOT_DWORDS) uint32
    prev_cb = None
    prev_player = None
    prev_scene_frame = None
    key_down = False
    n_ticks = n_rows = n_missed = 0
    last_flush = last_status = last_save = time.time()
    seconds = {}               # (world, scene, fps) -> playing seconds, for the status line

    def save_fields():
        d = {}
        d.update(slot_stats.arrays("s_"))
        d.update(player_stats.arrays("p_"))
        tmp = os.path.join(out_dir, "fields.tmp.npz")
        np.savez_compressed(tmp, **d)
        os.replace(tmp, os.path.join(out_dir, "fields.npz"))

    def flush():
        nonlocal rows
        if rows:
            ev.write(np.concatenate(rows).tobytes())
            rows = []

    try:
        while time.time() < end_at:
            now = time.time()
            # Mark key: edge-detected, works while the game has focus.
            ks = user32.GetAsyncKeyState(vk)
            down = bool(ks & 0x8000) or bool(ks & 1)      # bit 0: pressed since the last call
            if down and not key_down and last_tick is not None:
                live = sorted({int(x) for x in prev_cb[C.live_mask(prev_cb, prev_slots)]}) if prev_cb is not None else []
                m = {"t": now, "tick": last_tick, "world": cur_world, "scene": cur_scene, "fps": cur_fps,
                     "callbacks": ["%X" % c for c in live]}
                marks.append(m)
                with open(os.path.join(out_dir, "marks.json"), "w") as f:
                    json.dump(marks, f, indent=1)
                user32.MessageBeep(0xFFFFFFFF)
                print("tickhunt: mark %d at world %d scene %d (%d Hz)" % (len(marks), cur_world, cur_scene, cur_fps),
                      flush=True)
            key_down = down

            r = rd.read(C.VA_TICK, 4)
            if r is None:
                if k32.WaitForSingleObject(h, 0) == 0:
                    break
                time.sleep(0.5)
                continue
            tick, = struct.unpack("<I", r)
            if tick == last_tick:
                time.sleep(0.001)
                continue

            g = rd.read(C.VA_FPS, 4)
            cur_fps = struct.unpack("<I", g)[0] if g else 0
            cur_world = rd.u32(C.VA_WORLD)
            cur_scene = rd.u32(C.VA_SCENE)
            menu = rd.u32(C.VA_MENU)
            state0 = rd.u32(C.VA_STATE0)
            stk = rd.read(C.VA_STATE_DEPTH, 4 + 4 * 6)
            req = rd.u32(C.VA_MENU_REQUEST)
            if stk is not None:
                depth, *stack = struct.unpack("<7i", stk)
                cur_stack = (depth, tuple(stack), menu, req)
                if cur_stack != prev_stack:
                    states.write(json.dumps({"t": time.time(), "tick": tick, "depth": depth, "stack": stack,
                                             "menu": menu, "menu_request": req, "world": cur_world,
                                             "scene": cur_scene}) + "\n")
                    states.flush()
                    prev_stack = cur_stack
            if cur_world == 1 and time.time() - last_haunt >= 1.0:
                last_haunt = time.time()
                s = C.hauntings(rd)
                if s is not None:
                    s.update(t=last_haunt, tick=tick, fps=cur_fps, scene=cur_scene, menu=menu)
                    haunt.write(json.dumps(s) + "\n")
                    haunt.flush()
            sf = rd.read(C.VA_SCENE_FRAME, 4)
            blob = rd.read(C.SLOT_BASE, C.NSLOT * C.STRIDE)
            pblob = rd.read(C.PLAYER_BASE, C.PLAYER_DWORDS * 4)
            if blob is None or pblob is None:
                last_tick = tick
                continue
            flags = 0
            if menu:
                flags |= C.F_MENU
            if prev_scene_frame is not None and sf is not None and sf != prev_scene_frame:
                flags |= C.F_SCENE
            if state0 != 6:
                flags |= C.F_NOTGAME
            prev_scene_frame = sf

            slots = np.frombuffer(blob, np.uint32).reshape(C.NSLOT, C.STRIDE // 4)
            cb = slots[:, C.CB_DWORD].copy()
            live = C.live_mask(cb, slots)
            cur_u = slots[:, :C.SLOT_DWORDS].copy()
            player_u = np.frombuffer(pblob, np.uint32).copy()

            consecutive = last_tick is not None and tick - last_tick == 1
            if last_tick is not None and tick - last_tick > 1:
                n_missed += tick - last_tick - 1
            world_b = min(cur_world, 255)
            scene_b = min(cur_scene, 255)
            if consecutive and prev_slots is not None:
                same = live & (cb == prev_cb)
                if same.any():
                    for c in np.unique(cb[same]):
                        sel = same & (cb == c)
                        slot_stats.add((world_b, scene_b, int(c), cur_fps, flags), prev_slots[sel], cur_u[sel])
                player_stats.add((world_b, scene_b, 0xFFFFFFFF, cur_fps, flags), prev_player[None, :], player_u[None, :])

            # Event rows: live slots plus the player.
            idx = np.nonzero(live)[0]
            n = len(idx) + 1
            arr = np.zeros(n, C.ROW_DTYPE)
            arr["t"] = now
            arr["tick"] = tick
            arr["fps"] = min(cur_fps, 255)
            arr["world"] = world_b
            arr["scene"] = scene_b
            arr["flags"] = flags
            if len(idx):
                sl = slots[idx]
                arr["slot"][:-1] = idx
                arr["cb"][:-1] = cb[idx]
                arr["w"][:-1] = sl[:, C.W_FIRST:C.W_FIRST + 10]
                arr["pos"][:-1] = sl[:, 4:7].view(np.float32)
                arr["quat"][:-1] = sl[:, 0:4].view(np.float32)
                C.track(arr[:-1], sl, rd.u32)
            pf = player_u.view(np.float32)
            arr["slot"][-1] = C.PLAYER_SLOT
            arr["cb"][-1] = 0
            arr["w"][-1] = ([player_u[(va - C.PLAYER_BASE) // 4] for va in C.PLAYER_WORDS]
                            + [rd.u32(va) for va in C.EXTRA_WORDS])
            arr["pos"][-1] = pf[(C.VA_PPOS - C.PLAYER_BASE) // 4:(C.VA_PPOS - C.PLAYER_BASE) // 4 + 3]
            arr["quat"][-1] = [pf[(C.VA_PYAW - C.PLAYER_BASE) // 4], pf[(C.VA_HP - C.PLAYER_BASE) // 4], 0, 0]
            rows.append(arr)
            n_rows += n
            n_ticks += 1

            if cur_fps and not (flags & (C.F_MENU | C.F_NOTGAME)):
                k = (cur_world, cur_scene, cur_fps)
                seconds[k] = seconds.get(k, 0.0) + 1.0 / cur_fps

            prev_slots, prev_cb, prev_player = cur_u, cb, player_u
            last_tick = tick

            if now - last_flush > 2:
                flush()
                last_flush = now
            if now - last_save > 60:
                save_fields()
                last_save = now
            if not args.quiet and now - last_status > 15:
                s60 = seconds.get((cur_world, cur_scene, 60), 0.0)
                s30 = seconds.get((cur_world, cur_scene, 30), 0.0)
                print("tickhunt: %s  world %d scene %d  here: 60 Hz %.0f s, 30 Hz %.0f s  "
                      "(%d entities, %d marks, %d ticks missed)"
                      % (time.strftime("%H:%M:%S"), cur_world, cur_scene, s60, s30, len(idx), len(marks), n_missed),
                      flush=True)
                last_status = now
    except KeyboardInterrupt:
        print("tickhunt: stopped", flush=True)
    finally:
        flush()
        ev.close()
        states.close()
        haunt.close()
        save_fields()
        winmm.timeEndPeriod(1)
        meta.update({"end": time.time(), "ticks": n_ticks, "rows": n_rows, "missed_ticks": n_missed,
                     "marks": len(marks)})
        with open(os.path.join(out_dir, "meta.json"), "w") as f:
            json.dump(meta, f, indent=1)
        print("tickhunt: %d ticks, %d rows, %d missed, %d marks -> %s"
              % (n_ticks, n_rows, n_missed, len(marks), out_dir), flush=True)
    if args.report and n_ticks:
        import subprocess
        subprocess.call([sys.executable, "-I", os.path.join(os.path.dirname(os.path.abspath(__file__)), "report.py"),
                         out_dir])


if __name__ == "__main__":
    main()
