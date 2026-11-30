#!/usr/bin/env python3
"""Map the module stack in a game folder: what each DLL exports and what it loads.

Read-only. Useful when a folder already contains several proxies (a mod loader,
the store's own wrappers, plugin DLLs) and you need to know which one the game
actually resolves and what it chains to.

Usage:
  python tools/inspect-modules.py [--dir <game folder>] [--json]

The folder defaults to [game].dir in config.local.toml. Only DLLs in the folder
and in its immediate subfolders are inspected.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LOCAL_CONFIG = ROOT / "config.local.toml"


def load_config_dir() -> Path | None:
    if not LOCAL_CONFIG.is_file():
        return None
    try:
        import tomllib
    except ModuleNotFoundError:
        return None
    with LOCAL_CONFIG.open("rb") as fh:
        data = tomllib.load(fh)
    game_dir = data.get("game", {}).get("dir")
    return Path(game_dir) if game_dir else None


def u16(data: bytes, off: int) -> int:
    return struct.unpack_from("<H", data, off)[0]


def u32(data: bytes, off: int) -> int:
    return struct.unpack_from("<I", data, off)[0]


def cstr(data: bytes, off: int) -> str:
    end = data.find(b"\0", off)
    if end < 0:
        end = len(data)
    return data[off:end].decode("ascii", "replace")


class PE:
    def __init__(self, data: bytes):
        self.data = data
        if data[:2] != b"MZ":
            raise ValueError("no MZ header")
        pe_off = u32(data, 0x3C)
        if data[pe_off : pe_off + 4] != b"PE\0\0":
            raise ValueError("no PE signature")
        self.section_count = u16(data, pe_off + 6)
        opt = pe_off + 24
        self.magic = u16(data, opt)
        dd_off = opt + (96 if self.magic == 0x10B else 112)
        count = u32(data, dd_off - 4)
        self.dirs = [(u32(data, dd_off + 8 * i), u32(data, dd_off + 8 * i + 4)) for i in range(min(count, 16))]
        table = opt + u16(data, pe_off + 20)
        self.sections = []
        for i in range(self.section_count):
            off = table + 40 * i
            name = data[off : off + 8].split(b"\0")[0].decode("ascii", "replace")
            vsize, va, rawsize, rawptr = struct.unpack_from("<IIII", data, off + 8)
            self.sections.append((name, va, max(vsize, rawsize), rawptr, rawsize))

    def off(self, rva: int) -> int:
        for _name, va, span, rawptr, rawsize in self.sections:
            if va <= rva < va + span:
                delta = rva - va
                if delta >= rawsize:
                    raise ValueError("rva in uninitialised data")
                return rawptr + delta
        raise ValueError(f"rva 0x{rva:X} not mapped")

    def imports(self) -> list[str]:
        if len(self.dirs) < 2 or self.dirs[1][0] == 0:
            return []
        names = []
        desc = self.off(self.dirs[1][0])
        while True:
            entry = self.data[desc : desc + 20]
            if len(entry) < 20 or entry == b"\0" * 20:
                break
            name_rva = u32(self.data, desc + 12)
            if name_rva:
                names.append(cstr(self.data, self.off(name_rva)))
            desc += 20
        return names

    def exports(self) -> list[str]:
        if not self.dirs or self.dirs[0][0] == 0:
            return []
        base = self.off(self.dirs[0][0])
        count = u32(self.data, base + 24)
        names_rva = u32(self.data, base + 32)
        out = []
        for i in range(count):
            name_rva = u32(self.data, self.off(names_rva) + 4 * i)
            out.append(cstr(self.data, self.off(name_rva)))
        return out


def main() -> int:
    ap = argparse.ArgumentParser(add_help=True)
    ap.add_argument("--dir", help="game folder (default: [game].dir in config.local.toml)")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()

    folder = Path(args.dir) if args.dir else load_config_dir()
    if folder is None or not folder.is_dir():
        raise SystemExit("no folder given and config.local.toml has no [game].dir")

    files = sorted(folder.glob("*.dll")) + sorted(folder.glob("*/*.dll"))
    present = {p.name.lower() for p in files}
    rows = []
    for path in files:
        data = path.read_bytes()
        row = {
            "file": str(path.relative_to(folder)).replace("\\", "/"),
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest()[:12],
            "exports": [],
            "imports": [],
            "local_imports": [],
            "error": "",
        }
        try:
            pe = PE(data)
            row["exports"] = pe.exports()
            row["imports"] = pe.imports()
            row["local_imports"] = [n for n in row["imports"] if n.lower() in present and n.lower() != path.name.lower()]
        except Exception as exc:  # noqa: BLE001 - a broken DLL is a finding, not a crash
            row["error"] = str(exc)
        rows.append(row)

    if args.json:
        print(json.dumps(rows, indent=2))
        return 0

    print(f"modules in {folder}")
    for row in rows:
        print(f"\n{row['file']}  {row['size']} bytes  sha256 {row['sha256']}")
        if row["error"]:
            print(f"  unreadable: {row['error']}")
            continue
        exp = ", ".join(row["exports"][:8]) or "-"
        if len(row["exports"]) > 8:
            exp += f", ... ({len(row['exports'])} total)"
        print(f"  exports: {exp}")
        imp = ", ".join(row["imports"]) or "-"
        print(f"  imports: {imp}")
        if row["local_imports"]:
            print(f"  chains to: {', '.join(row['local_imports'])}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
