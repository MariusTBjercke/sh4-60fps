#!/usr/bin/env python3
"""Verify the patch sites in data/sites.json against a SILENT HILL 4.exe copy.

Read-only: nothing is written to the game or to the exe.

Usage:
  python tools/verify-sites.py [--exe PATH] [--search] [--json]

The exe defaults to [game].exe in config.local.toml (git-ignored, see
config.example.toml). Without a path and without a config file the script
fails with an explanation.

  --search   locate each site by its masked signature instead of trusting the
             RVA; the signature must match exactly once in the named section.
             Use after a game update, or to re-derive the table on another build.

Exit code: 0 when every site verifies, 1 otherwise.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SITES = ROOT / "data" / "sites.json"
LOCAL_CONFIG = ROOT / "config.local.toml"


def load_config_exe() -> Path | None:
    if not LOCAL_CONFIG.is_file():
        return None
    try:
        import tomllib
    except ModuleNotFoundError:  # Python < 3.11
        return None
    with LOCAL_CONFIG.open("rb") as fh:
        data = tomllib.load(fh)
    exe = data.get("game", {}).get("exe")
    return Path(exe) if exe else None


def parse_hex(text: str) -> bytes:
    parts = text.replace(",", " ").split()
    return bytes(int(p, 16) for p in parts)


def pe_info(data: bytes) -> dict:
    if data[:2] != b"MZ":
        raise SystemExit("not a PE file (no MZ header)")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe : pe + 4] != b"PE\0\0":
        raise SystemExit("not a PE file (no PE signature)")
    section_count = struct.unpack_from("<H", data, pe + 6)[0]
    opt_size = struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    if magic == 0x10B:
        image_base = struct.unpack_from("<I", data, opt + 0x1C)[0]
    elif magic == 0x20B:
        image_base = struct.unpack_from("<Q", data, opt + 0x18)[0]
    else:
        raise SystemExit(f"unknown optional-header magic 0x{magic:X}")
    file_align = struct.unpack_from("<I", data, opt + 0x24)[0] or 0x200
    sections = []
    table = opt + opt_size
    for i in range(section_count):
        off = table + 40 * i
        name = data[off : off + 8].split(b"\0")[0].decode("ascii", "replace")
        vsize, va, rawsize, rawptr = struct.unpack_from("<IIII", data, off + 8)
        # The loader maps the raw data rounded up to FileAlignment, so code in the
        # slack after .text's raw size (the 1.0.0.1 cave at 0x5B6290) is loaded.
        mapped = min((rawsize + file_align - 1) // file_align * file_align, max(vsize, rawsize))
        sections.append(
            {
                "name": name,
                "va": va,
                "vsize": vsize,
                "rawptr": rawptr,
                "rawsize": rawsize,
                "mapped": mapped,
            }
        )
    return {"image_base": image_base, "sections": sections, "pe_offset": pe}


def section_of(info: dict, name: str) -> dict:
    for sec in info["sections"]:
        if sec["name"] == name:
            return sec
    raise SystemExit(f"section {name} not found")


def rva_to_offset(info: dict, rva: int) -> int:
    for sec in info["sections"]:
        span = max(sec["vsize"], sec["rawsize"])
        if sec["va"] <= rva < sec["va"] + span:
            return sec["rawptr"] + (rva - sec["va"])
    raise SystemExit(f"RVA 0x{rva:X} is not inside any section")


def signature_regex(signature: str) -> re.Pattern[bytes]:
    parts = signature.replace(",", " ").split()
    out = bytearray()
    for part in parts:
        if part == "??":
            out += b"."
        else:
            out += re.escape(bytes([int(part, 16)]))
    return re.compile(bytes(out), re.DOTALL)


def main() -> int:
    ap = argparse.ArgumentParser(add_help=True)
    ap.add_argument("exe", nargs="?", help="path to SILENT HILL 4.exe")
    ap.add_argument("--exe", dest="exe_opt", help="path to SILENT HILL 4.exe")
    ap.add_argument("--search", action="store_true", help="locate sites by signature")
    ap.add_argument("--json", action="store_true", help="machine-readable output")
    args = ap.parse_args()

    exe_path = Path(args.exe_opt or args.exe) if (args.exe_opt or args.exe) else load_config_exe()
    if exe_path is None:
        raise SystemExit(
            "no exe given and config.local.toml is missing or has no [game].exe;\n"
            "copy config.example.toml to config.local.toml and set the path, or pass the exe"
        )
    if not exe_path.is_file():
        raise SystemExit(f"exe not found: {exe_path}")

    table = json.loads(SITES.read_text(encoding="utf-8"))
    data = exe_path.read_bytes()
    info = pe_info(data)
    digest = hashlib.sha256(data).hexdigest()
    expected = table["game"]

    results = []
    failed = 0

    for site in table["sites"]:
        sid = site["id"]
        original = parse_hex(site["original"])
        sec = section_of(info, site["section"])

        if args.search:
            sig = signature_regex(site["signature"])
            start = sec["rawptr"]
            chunk = data[start : start + sec["mapped"]]
            hits = [m.start() for m in sig.finditer(chunk)]
            if len(hits) != 1:
                results.append(
                    {
                        "id": sid,
                        "ok": False,
                        "reason": f"signature matched {len(hits)} times (need 1)",
                    }
                )
                failed += 1
                continue
            offset = start + hits[0] + site["signature_offset"]
            va = info["image_base"] + sec["va"] + (offset - sec["rawptr"])
        else:
            offset = rva_to_offset(info, int(site["rva"], 16))
            va = info["image_base"] + int(site["rva"], 16)

        got = data[offset : offset + len(original)]
        ok = got == original
        results.append(
            {
                "id": sid,
                "ok": ok,
                "va": f"0x{va:08X}",
                "file_offset": f"0x{offset:06X}",
                "expected": " ".join(f"{b:02X}" for b in original),
                "found": " ".join(f"{b:02X}" for b in got),
                "reason": "" if ok else "original bytes differ",
            }
        )
        if not ok:
            failed += 1

    if args.json:
        print(
            json.dumps(
                {
                    "exe": str(exe_path),
                    "size": len(data),
                    "sha256": digest,
                    "build_matches": digest == expected["sha256"],
                    "search": args.search,
                    "sites": results,
                },
                indent=2,
            )
        )
        return 1 if failed else 0

    print(f"{exe_path.name}  {len(data)} bytes  sha256 {digest}")
    if digest == expected["sha256"]:
        print(f"build matches data/sites.json ({expected['edition']})")
    else:
        print(
            "WARNING: sha256 differs from data/sites.json "
            f"(expected {expected['sha256']}). Re-verify with --search."
        )
    for r in results:
        if r["ok"]:
            print(f"ok   {r['id']:<22} VA {r['va']}  file {r['file_offset']}  {r['found']}")
        else:
            print(f"FAIL {r['id']:<22} {r['reason']}")
            if r.get("found") is not None:
                print(f"     expected {r['expected']}, found {r['found']} at {r.get('va')}")
    print(f"{len(results) - failed}/{len(results)} sites ok")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
