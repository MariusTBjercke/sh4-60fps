"""Tick hunt report: which entity behaviour runs at a different rate per second at 60 and 30 Hz.

Usage:
  python -I tools\\tickhunt\\report.py local\\hunt\\<session>          # writes <session>\\report.md
  python -I tools\\tickhunt\\report.py --entlog local\\slugs.csv [--out report.md]
Options: --include-scenes (also count cutscene ticks), --min-seconds 10 (per rate, per entity type)

Ratio = per-second rate at 60 Hz / at 30 Hz. ~2 = counted per tick (a candidate), ~1 = fine.
See docs/architecture/TICK-HUNT.md.
"""
import argparse
import csv
import gzip
import json
import math
import os
import sys
import time
from collections import defaultdict

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402

TELEPORT = 300.0          # a position jump larger than this per tick is a respawn/warp, not motion
LN2 = math.log(2.0)


# ---------------------------------------------------------------- loading

def load_session(d):
    # Read what is there: a recorder window closed mid-session leaves a truncated gzip stream.
    import zlib
    dec = zlib.decompressobj(16 + zlib.MAX_WBITS)
    parts = []
    with open(os.path.join(d, "events.bin.gz"), "rb") as f:
        for chunk in iter(lambda: f.read(1 << 22), b""):
            try:
                parts.append(dec.decompress(chunk))
            except zlib.error:
                break
    raw = b"".join(parts)
    n = len(raw) // C.ROW_DTYPE.itemsize
    return np.frombuffer(raw[: n * C.ROW_DTYPE.itemsize], C.ROW_DTYPE)


def load_entlog(path):
    """entlog.py CSV -> rows. No quaternion; the player row comes from px/py/pz/php."""
    out = []
    seen_tick = set()
    with open(path, newline="") as f:
        rd = csv.reader(f)
        head = next(rd)
        ix = {k: i for i, k in enumerate(head)}
        for r in rd:
            if len(r) < len(head):
                continue
            t = float(r[ix["t"]]); tick = int(r[ix["tick"]]); fps = int(r[ix["fps"]])
            world = int(r[ix["world"]]); scene = int(r[ix["scene"]]); menu = int(r[ix["menu"]])
            flags = C.F_MENU if menu else 0
            ws = [int(r[ix["w%x" % o]], 16) for o in C.W_OFFSETS]
            out.append((t, tick, fps, min(world, 255), min(scene, 255), flags, int(r[ix["slot"]]),
                        int(r[ix["cb"]], 16), ws, (float(r[ix["x"]]), float(r[ix["y"]]), float(r[ix["z"]])),
                        (np.nan,) * 4))
            if tick not in seen_tick:
                seen_tick.add(tick)
                out.append((t, tick, fps, min(world, 255), min(scene, 255), flags, C.PLAYER_SLOT, 0, [0] * 10,
                            (float(r[ix["px"]]), float(r[ix["py"]]), float(r[ix["pz"]])),
                            (np.nan, float(r[ix["php"]]), 0, 0)))
    return np.array(out, C.ROW_DTYPE)


# ---------------------------------------------------------------- statistics

def count_compare(n60, s60, n30, s30):
    """Poisson counts over seconds -> (r60, r30, ratio, z vs 1, z vs 2)."""
    if s60 <= 0 or s30 <= 0:
        return None
    r60, r30 = n60 / s60, n30 / s30
    a, b = n60 + 0.5, n30 + 0.5
    lr = math.log((a / s60) / (b / s30))
    se = math.sqrt(1 / a + 1 / b)
    return r60, r30, math.exp(lr), lr / se, (lr - LN2) / se


def window_compare(w60, w30):
    """Per-window rates (lists) -> (m60, m30, ratio, z vs 1, z vs 2) on the log of the means."""
    if len(w60) < 3 or len(w30) < 3:
        return None
    m60, m30 = float(np.mean(w60)), float(np.mean(w30))
    if m60 <= 0 or m30 <= 0:
        return None
    se60 = float(np.std(w60, ddof=1)) / math.sqrt(len(w60)) / m60
    se30 = float(np.std(w30, ddof=1)) / math.sqrt(len(w30)) / m30
    se = math.sqrt(se60 ** 2 + se30 ** 2) or 1e-9
    lr = math.log(m60 / m30)
    return m60, m30, m60 / m30, lr / se, (lr - LN2) / se


def verdict(ratio, z1, z2):
    if z1 > 2.5 and abs(z2) < 2.5 and ratio > 1.4:
        return "PER TICK?"
    if z1 < -2.5 and ratio < 0.7:
        return "SLOWER AT 60?"
    if abs(z1) < 2.0 and z2 < -2.5:
        return "ok"
    return "unclear"


def quat_angle(q0, q1):
    dot = np.abs(np.sum(q0 * q1, axis=1))
    # A still object with a rounded quaternion (norm 0.99997) would otherwise turn a little every tick.
    dot = dot / (np.linalg.norm(q0, axis=1) * np.linalg.norm(q1, axis=1))
    return 2.0 * np.arccos(np.clip(dot, 0.0, 1.0))


# ---------------------------------------------------------------- analysis

class Group:
    __slots__ = ("steps", "word_chg", "state_chg", "sub_chg", "trans", "sub_trans", "win_dist", "win_turn",
                 "has_turn", "slots")

    def __init__(self):
        self.steps = 0
        self.word_chg = np.zeros(10, np.int64)
        self.state_chg = 0
        self.sub_chg = 0
        self.trans = defaultdict(int)
        self.sub_trans = defaultdict(int)
        self.win_dist = []
        self.win_turn = []
        self.has_turn = False
        self.slots = set()


def analyse(rows, include_scenes):
    bad = C.F_MENU | C.F_NOTGAME | (0 if include_scenes else C.F_SCENE)
    order = np.lexsort((rows["tick"], rows["slot"]))
    r = rows[order]
    nxt = slice(1, None)
    cur = slice(None, -1)
    valid = ((r["slot"][nxt] == r["slot"][cur]) & (r["cb"][nxt] == r["cb"][cur])
             & (r["tick"][nxt] == r["tick"][cur] + 1) & (r["fps"][nxt] == r["fps"][cur])
             & ((r["flags"][nxt] & bad) == 0) & ((r["flags"][cur] & bad) == 0)
             & ((r["fps"][nxt] == 30) | (r["fps"][nxt] == 60)))
    a = r[cur][valid]
    b = r[nxt][valid]
    is_player = a["slot"] == C.PLAYER_SLOT

    dpos = np.linalg.norm(b["pos"].astype(np.float64) - a["pos"], axis=1)
    dpos[~np.isfinite(dpos) | (dpos > TELEPORT)] = 0.0
    qa = a["quat"].astype(np.float64)
    qb = b["quat"].astype(np.float64)
    qn = np.linalg.norm(qa, axis=1)
    quat_ok = np.isfinite(qn) & (np.abs(qn - 1.0) < 0.02) & (np.abs(np.linalg.norm(qb, axis=1) - 1.0) < 0.02)
    turn = np.zeros(len(a))
    turn[quat_ok] = quat_angle(qa[quat_ok], qb[quat_ok])
    # Player: quat[0] is the body yaw in radians.
    yaw_ok = is_player & np.isfinite(qa[:, 0]) & np.isfinite(qb[:, 0])
    dy = np.abs(np.angle(np.exp(1j * (qb[:, 0] - qa[:, 0]))))
    turn[yaw_ok] = dy[yaw_ok]
    has_turn = quat_ok | yaw_ok
    turn[turn > 1.5] = 0.0            # a snap, not a turn

    wchg = a["w"] != b["w"]
    st_a = (a["w"][:, 2] & 0xFFFF).astype(np.int64)
    st_b = (b["w"][:, 2] & 0xFFFF).astype(np.int64)
    sub_a = (a["w"][:, 2] >> 16).astype(np.int64)
    sub_b = (b["w"][:, 2] >> 16).astype(np.int64)
    cbkey = np.where(is_player, 0xFFFFFFFF, a["cb"]).astype(np.int64)

    groups = defaultdict(Group)
    keys = np.stack([b["world"].astype(np.int64), b["scene"].astype(np.int64), cbkey, b["fps"].astype(np.int64)], 1)
    ukeys, inv = np.unique(keys, axis=0, return_inverse=True)
    inv = inv.ravel()
    sec = np.floor(b["t"]).astype(np.int64)
    for gi, k in enumerate(ukeys):
        m = inv == gi
        g = groups[tuple(int(x) for x in k)]
        g.steps = int(m.sum())
        g.word_chg = wchg[m].sum(0)
        g.slots = set(int(s) for s in np.unique(a["slot"][m]))
        if k[2] != 0xFFFFFFFF:
            sc = m & (st_a != st_b)
            g.state_chg = int(sc.sum())
            for x, y in zip(st_a[sc], st_b[sc]):
                g.trans[(int(x), int(y))] += 1
            ss = m & (st_a == st_b) & (sub_a != sub_b)
            g.sub_chg = int(ss.sum())
            for s, x, y in zip(st_a[ss], sub_a[ss], sub_b[ss]):
                g.sub_trans[(int(s), int(x), int(y))] += 1
        # 1-second windows per slot: distance and turn per second; drop part-filled windows.
        fps = int(k[3])
        slot = a["slot"][m].astype(np.int64)
        wk = slot * 10 ** 10 + sec[m]
        uw, winv, wcnt = np.unique(wk, return_inverse=True, return_counts=True)
        full = wcnt >= fps * 0.9
        dsum = np.bincount(winv, dpos[m], len(uw))
        g.win_dist = list((dsum / wcnt * fps)[full])
        ht = has_turn[m]
        if ht.mean() > 0.9:
            g.has_turn = True
            tsum = np.bincount(winv, turn[m], len(uw))
            g.win_turn = list((tsum / wcnt * fps)[full])
    return groups


def merge_scenes(groups):
    """(world, scene, cb, fps) -> (cb, fps) totals, for entity types seen in several scenes."""
    out = defaultdict(Group)
    rates = defaultdict(set)
    for (w, s, cb, fps) in groups:
        rates[(w, s, cb)].add(fps)
    for (w, s, cb, fps), g in groups.items():
        if rates[(w, s, cb)] != {30, 60}:
            continue          # a scene seen at one rate only would skew the totals
        o = out[(0, 0, cb, fps)]
        o.steps += g.steps
        o.word_chg = o.word_chg + g.word_chg
        o.state_chg += g.state_chg
        o.sub_chg += g.sub_chg
        for k, v in g.trans.items():
            o.trans[k] += v
        for k, v in g.sub_trans.items():
            o.sub_trans[k] += v
        o.win_dist += g.win_dist
        o.win_turn += g.win_turn
        o.has_turn = o.has_turn or g.has_turn
        o.slots |= g.slots
    return out


def compare(groups, min_seconds):
    """Rows of (key3, metric, r60, r30, ratio, z1, z2, n60, n30, verdict) for every pair with both rates."""
    rows = []
    pairs = defaultdict(dict)
    for (w, s, cb, fps), g in groups.items():
        pairs[(w, s, cb)][fps] = g
    for k3, d in pairs.items():
        if 60 not in d or 30 not in d:
            continue
        g6, g3 = d[60], d[30]
        s6, s3 = g6.steps / 60.0, g3.steps / 30.0
        if s6 < min_seconds or s3 < min_seconds:
            continue
        player = k3[2] == 0xFFFFFFFF

        def add(metric, res, n6, n3):
            if res is None:
                return
            rows.append((k3, metric, res[0], res[1], res[2], res[3], res[4], n6, n3, verdict(*res[2:5])))

        if not player:
            if g6.state_chg + g3.state_chg >= 8:
                add("state switches /s", count_compare(g6.state_chg, s6, g3.state_chg, s3), g6.state_chg, g3.state_chg)
            if g6.sub_chg + g3.sub_chg >= 8:
                add("sub-state switches /s", count_compare(g6.sub_chg, s6, g3.sub_chg, s3), g6.sub_chg, g3.sub_chg)
            for t in set(g6.trans) | set(g3.trans):
                n6, n3 = g6.trans.get(t, 0), g3.trans.get(t, 0)
                if n6 + n3 >= 8:
                    add("state %d -> %d /s" % t, count_compare(n6, s6, n3, s3), n6, n3)
            for t in set(g6.sub_trans) | set(g3.sub_trans):
                n6, n3 = g6.sub_trans.get(t, 0), g3.sub_trans.get(t, 0)
                if n6 + n3 >= 8:
                    add("state %d: sub %d -> %d /s" % t, count_compare(n6, s6, n3, s3), n6, n3)
        names = C.PLAYER_WORD_NAMES if player else ["+0x%X" % o for o in C.W_OFFSETS]
        if k3[2] in C.TRACK:
            names[6:] = C.TRACK_NAMES
        for i in range(10):
            if player and names[i] == "sceneframe":
                continue
            if not player and C.W_OFFSETS[i] == 0x410:
                continue
            n6, n3 = int(g6.word_chg[i]), int(g3.word_chg[i])
            # A word that changes on (almost) every tick is a value, not an event; the field table covers it.
            if n6 + n3 >= 8 and n6 < 0.5 * g6.steps and n3 < 0.5 * g3.steps:
                add("word %s changes /s" % names[i], count_compare(n6, s6, n3, s3), n6, n3)
        add("distance /s", window_compare(g6.win_dist, g3.win_dist), len(g6.win_dist), len(g3.win_dist))
        if g6.has_turn and g3.has_turn:
            add("turn rad/s", window_compare(g6.win_turn, g3.win_turn), len(g6.win_turn), len(g3.win_turn))
    return rows


def field_suspects(fields, include_scenes, min_seconds, top):
    """From fields.npz: per (world, scene, cb), dwords whose change rate or |d| per second doubles at 60."""
    out = {}
    for prefix, width in (("s_", C.SLOT_DWORDS), ("p_", C.PLAYER_DWORDS)):
        if prefix + "ticks" not in fields:
            continue
        keys = fields[prefix + "keys"]
        acc = {}
        for i, (w, s, cb, fps, flags) in enumerate(keys):
            if flags & (C.F_MENU | C.F_NOTGAME):
                continue
            if (flags & C.F_SCENE) and not include_scenes:
                continue
            if fps not in (30, 60):
                continue
            k = (int(w), int(s), int(cb), int(fps))
            t = acc.setdefault(k, [0, np.zeros(width), np.zeros(width), np.zeros(width)])
            t[0] += int(fields[prefix + "ticks"][i])
            t[1] += fields[prefix + "nchg"][i]
            t[2] += fields[prefix + "sumabs"][i]
            t[3] += fields[prefix + "ninc"][i]
        for (w, s, cb, fps), t6 in acc.items():
            if fps != 60 or (w, s, cb, 30) not in acc:
                continue
            t3 = acc[(w, s, cb, 30)]
            s6, s3 = t6[0] / 60.0, t3[0] / 30.0
            if s6 < min_seconds or s3 < min_seconds:
                continue
            found = []
            for off in range(width):
                n6, n3 = t6[1][off], t3[1][off]
                if n6 < 20 or n3 < 20:
                    continue
                f6, f3 = n6 / t6[0], n3 / t3[0]          # fraction of ticks it changed
                counter = t6[3][off] > 0.9 * n6 and t3[3][off] > 0.9 * n3 and f6 > 0.9 and f3 > 0.9
                a6, a3 = t6[2][off] / s6, t3[2][off] / s3
                res_n = count_compare(n6, s6, n3, s3)
                ratio_d = a6 / a3 if a3 > 0 else float("inf")
                # Per-tick step: the value moves on most ticks at both rates and its |d| per second doubles.
                if counter:
                    found.append((1e9, off, "+1 per tick (counter)", res_n[2], ratio_d, f6, f3, a6, a3))
                elif (f6 > 0.3 and f3 > 0.3 and a3 > 1e-6 and 1.6 < ratio_d < 2.6
                      and t6[2][off] / n6 < 1000 and t3[2][off] / n3 < 1000):   # steps, not garbage
                    found.append((abs(math.log(ratio_d) - LN2) * -1 + 10, off, "step x2", res_n[2], ratio_d, f6, f3, a6, a3))
                elif res_n[3] > 3 and abs(res_n[4]) < 2 and f6 < 0.1 and f3 < 0.1:   # events, not motion
                    found.append((res_n[3], off, "changes/s x2", res_n[2], ratio_d, f6, f3, a6, a3))
            found.sort(key=lambda x: -x[0])
            if found:
                out[(w, s, cb, prefix)] = found[:top]
    return out


# ---------------------------------------------------------------- report

def cb_name(cb, known):
    if cb == 0xFFFFFFFF:
        return "player", known.get("PLAYER", "")
    h = "%X" % cb
    return "0x" + h, known.get(h, "")


def fmt(x):
    if x == 0:
        return "0"
    if abs(x) >= 100:
        return "%.0f" % x
    if abs(x) >= 1:
        return "%.2f" % x
    return "%.3g" % x


def haunting_rates(haunts):
    """index -> {60: [age ticks, play seconds], 30: ..., first/last strength, candle}."""
    out = {}
    for s in haunts:
        for i, strength, candle, state, age in s["h"]:
            v = out.setdefault(i, {60: [0, 0.0], 30: [0, 0.0], "first": strength})
            v["last"], v["candle"] = strength, candle
    for a, b in zip(haunts, haunts[1:]):
        # Play time stops in menus; a gap means the room was left (the age then jumps once).
        if b["t"] - a["t"] > 3 or a["fps"] != b["fps"] or a["menu"] or b["menu"] or b["fps"] not in (60, 30):
            continue
        sec = (b["play"] - a["play"]) / b["fps"]
        ages = {h[0]: h[4] for h in a["h"] if h[3] == 1}
        for i, _, _, state, age in b["h"]:
            if state == 1 and i in ages and sec > 0 and age >= ages[i]:
                out[i][b["fps"]][0] += age - ages[i]
                out[i][b["fps"]][1] += sec
    return out


def write_report(path, title, rows_ev, groups, cmp_rows, cmp_all, fsus, marks, meta, ini_path, known, args, haunts=()):
    L = []
    P = L.append
    P("# Tick hunt report: %s" % title)
    P("")
    P("Generated %s by `tools/tickhunt/report.py`. Ratio = per-second rate at 60 Hz / at 30 Hz: "
      "**~2 = counted per tick**, ~1 = fine. z1 = distance from ratio 1, z2 = from ratio 2 (|z| < 2 is "
      "within noise). Cutscene ticks %s." % (time.strftime("%Y-%m-%d %H:%M"),
                                            "included" if args.include_scenes else "excluded"))
    P("")
    if meta:
        dur = (meta.get("end", 0) - meta.get("start", 0)) / 60.0
        P("Session: %.0f min, %s ticks, %s missed by the recorder, %s marks; exe %s…, d3d8 %s…" % (
            dur, meta.get("ticks"), meta.get("missed_ticks"), meta.get("marks"),
            str(meta.get("exe_sha256", "?"))[:8], str(meta.get("d3d8_sha256", "?"))[:8]))
        P("")
    if ini_path and os.path.exists(ini_path):
        off = []
        sec = ""
        for line in open(ini_path, encoding="utf-8", errors="replace"):
            line = line.split(";")[0].strip()
            if line.startswith("["):
                sec = line
            elif "=" in line and sec in ("[tick]", "[fixes]"):
                k, v = [x.strip() for x in line.split("=", 1)]
                if v == "0":
                    off.append(sec[1:-1] + "." + k)
        P("Ini keys off during the session: %s" % (", ".join(off) if off else "none"))
        P("")

    # Coverage
    P("## Where you played")
    P("")
    P("Entity-seconds per scene and rate (live slots × seconds of play). A scene needs time at both "
      "rates before anything in it can be compared.")
    P("")
    P("| World | Scene | Entity type | Slots | 60 Hz s | 30 Hz s | Known |")
    P("|---|---|---|---|---|---|---|")
    cov = defaultdict(dict)
    for (w, s, cb, fps), g in groups.items():
        cov[(w, s, cb)][fps] = g
    for (w, s, cb) in sorted(cov):
        d = cov[(w, s, cb)]
        s6 = d[60].steps / 60.0 if 60 in d else 0.0
        s3 = d[30].steps / 30.0 if 30 in d else 0.0
        slots = set()
        for g in d.values():
            slots |= g.slots
        name, kn = cb_name(cb, known)
        warn = "" if (s6 >= args.min_seconds and s3 >= args.min_seconds) else " ⚠"
        P("| %d | %d | %s | %d | %.0f | %.0f%s | %s |" % (w, s, name, len(slots), s6, s3, warn, kn))
    P("")

    flagged = [r for r in cmp_rows + cmp_all if r[9] in ("PER TICK?", "SLOWER AT 60?")]
    flagged.sort(key=lambda r: -abs(r[5]))
    P("## Candidates")
    P("")
    if not flagged:
        P("Nothing differs clearly between 60 and 30 Hz.")
    else:
        P("| World/scene | Entity type | Known | Metric | 60 Hz | 30 Hz | Ratio | z1 | z2 | n 60/30 | Verdict |")
        P("|---|---|---|---|---|---|---|---|---|---|---|")
        for (k3, metric, r6, r3, ratio, z1, z2, n6, n3, v) in flagged:
            name, kn = cb_name(k3[2], known)
            where = "all" if k3[0] == 0 else "%d/%d" % (k3[0], k3[1])
            P("| %s | %s | %s | %s | %s | %s | **%.2f** | %.1f | %.1f | %d/%d | %s |" % (
                where, name, kn, metric, fmt(r6), fmt(r3), ratio, z1, z2, n6, n3, v))
    P("")

    P("## All comparisons")
    P("")
    P("Per entity type and scene; `all` rows add the scenes together.")
    P("")
    by = defaultdict(list)
    for r in cmp_rows + cmp_all:
        by[(r[0][2], r[0][0], r[0][1])].append(r)
    for (cb, w, s) in sorted(by, key=lambda k: (k[0], k[1] == 0, k[1], k[2])):
        name, kn = cb_name(cb, known)
        P("### %s %s — %s" % (name, "(%s)" % kn if kn else "", "all scenes" if w == 0 else "world %d scene %d" % (w, s)))
        P("")
        P("| Metric | 60 Hz | 30 Hz | Ratio | z1 | z2 | n 60/30 | Verdict |")
        P("|---|---|---|---|---|---|---|---|")
        for (k3, metric, r6, r3, ratio, z1, z2, n6, n3, v) in sorted(by[(cb, w, s)], key=lambda r: -abs(r[5])):
            P("| %s | %s | %s | %.2f | %.1f | %.1f | %d/%d | %s |" % (metric, fmt(r6), fmt(r3), ratio, z1, z2, n6, n3, v))
        P("")

    if fsus:
        P("## Fields that move twice as fast")
        P("")
        P("From `fields.npz`: per dword of the slot (offset from the slot base; the draw object is "
          "`+0x000`–`+0x0FF`, the entity's own work follows) or of the player struct `0x010A0F20`. "
          "`step x2`: the value steps on most ticks and its total change per second doubles. "
          "`counter`: +1 every tick at both rates (fine if it is compared to an fps-scaled limit). "
          "Noisy by nature; use it after a behaviour row is flagged.")
        P("")
        for (w, s, cb, prefix) in sorted(fsus):
            name, kn = cb_name(cb, known)
            P("### %s %s — world %d scene %d" % (name, "(%s)" % kn if kn else "", w, s))
            P("")
            P("| Offset | Kind | changes ratio | abs-change ratio | changed 60/30 | abs/s 60 | abs/s 30 |")
            P("|---|---|---|---|---|---|---|")
            for (_, off, kind, rn, rd, f6, f3, a6, a3) in fsus[(w, s, cb, prefix)]:
                where = "+0x%03X" % (off * 4) if prefix == "s_" else "0x%08X" % (C.PLAYER_BASE + off * 4)
                P("| %s | %s | %.2f | %.2f | %.0f%%/%.0f%% | %s | %s |" % (where, kind, rn, rd, f6 * 100, f3 * 100,
                                                                          fmt(a6), fmt(a3)))
            P("")

    if haunts:
        P("## Hauntings in room 302")
        P("")
        P("From `hauntings.jsonl` (once a second in world 1). Age per second of play should be 30 at both "
          "rates; cleared = by candle, faded = by itself. Cleared %d → %d, faded %d → %d." % (
              haunts[0]["cleared"], haunts[-1]["cleared"], haunts[0]["faded"], haunts[-1]["faded"]))
        P("")
        P("| Haunting | Age/s at 60 Hz | Age/s at 30 Hz | Seconds 60/30 | Strength first → last | Candle damage last |")
        P("|---|---|---|---|---|---|")
        for i, v in sorted(haunting_rates(haunts).items()):
            P("| %d | %s | %s | %.0f/%.0f | %.0f → %.0f | %.0f |" % (
                i, fmt(v[60][0] / v[60][1]) if v[60][1] else "-", fmt(v[30][0] / v[30][1]) if v[30][1] else "-",
                v[60][1], v[30][1], v["first"], v["last"], v["candle"]))
        P("")

    if marks:
        P("## Marks")
        P("")
        P("| # | Time | World/scene | Rate | Entity types alive | Flagged here |")
        P("|---|---|---|---|---|---|")
        for i, m in enumerate(marks, 1):
            here = sorted({r[1] + " (" + cb_name(r[0][2], known)[0] + ")" for r in flagged
                           if r[0][0] == m["world"] and r[0][1] == m["scene"]})
            P("| %d | %s | %d/%d | %d | %s | %s |" % (
                i, time.strftime("%H:%M:%S", time.localtime(m["t"])), m["world"], m["scene"], m["fps"],
                ", ".join("0x" + c for c in m["callbacks"]) or "-", "; ".join(here) or "-"))
        P("")

    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(L) + "\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("session", nargs="?")
    ap.add_argument("--entlog")
    ap.add_argument("--out")
    ap.add_argument("--include-scenes", action="store_true")
    ap.add_argument("--min-seconds", type=float, default=10.0)
    ap.add_argument("--top", type=int, default=12)
    args = ap.parse_args()
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "known.json")) as f:
        known = json.load(f)

    meta, marks, fields, ini, haunts = {}, [], None, None, []
    if args.entlog:
        rows = load_entlog(args.entlog)
        out = args.out or os.path.splitext(args.entlog)[0] + "-report.md"
        title = os.path.basename(args.entlog)
    elif args.session:
        d = args.session
        rows = load_session(d)
        out = args.out or os.path.join(d, "report.md")
        title = os.path.basename(os.path.normpath(d))
        for name in ("meta.json", "marks.json"):
            p = os.path.join(d, name)
            if os.path.exists(p):
                with open(p) as f:
                    if name == "meta.json":
                        meta = json.load(f)
                    else:
                        marks = json.load(f)
        p = os.path.join(d, "hauntings.jsonl")
        if os.path.exists(p):
            with open(p) as f:
                for line in f:
                    try:
                        haunts.append(json.loads(line))
                    except ValueError:
                        break               # a line cut off when the window was closed
        p = os.path.join(d, "fields.npz")
        if os.path.exists(p):
            fields = dict(np.load(p))
        ini = os.path.join(d, "sh4_60fps.ini")
    else:
        ap.error("give a session directory or --entlog")

    groups = analyse(rows, args.include_scenes)
    cmp_rows = compare(groups, args.min_seconds)
    merged = merge_scenes(groups)
    multi = defaultdict(set)
    both = defaultdict(set)
    for (w, s, cb, fps) in groups:
        both[(w, s, cb)].add(fps)
    for (w, s, cb), r in both.items():
        if r == {30, 60}:
            multi[cb].add((w, s))
    cmp_all = [r for r in compare(merged, args.min_seconds) if len(multi[r[0][2]]) > 1]
    fsus = field_suspects(fields, args.include_scenes, args.min_seconds, args.top) if fields else {}
    write_report(out, title, rows, groups, cmp_rows, cmp_all, fsus, marks, meta, ini, known, args, haunts)
    n_flag = sum(1 for r in cmp_rows + cmp_all if r[9] in ("PER TICK?", "SLOWER AT 60?"))
    print("report: %d rows, %d comparisons, %d flagged -> %s" % (len(rows), len(cmp_rows) + len(cmp_all), n_flag, out))


if __name__ == "__main__":
    main()
