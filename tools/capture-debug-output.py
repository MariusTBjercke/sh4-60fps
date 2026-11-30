#!/usr/bin/env python3
"""Capture OutputDebugString from every process in this session.

The sh4modloader framework (d3d8.dll upstream) reports plugin loading through
OutputDebugString and writes no log of its own, so this is how a run proves
that plugins\\OTSMod.dll was still loaded. It uses the standard DBWIN protocol
that Sysinternals DebugView uses, without a debugger attach:

  CreateEvent("DBWIN_BUFFER_READY"), CreateEvent("DBWIN_DATA_READY"),
  CreateFileMapping("DBWIN_BUFFER") then read {DWORD pid, char text[4095]}.

Usage:
  python tools\\capture-debug-output.py [--seconds N] [--out PATH]

Without --seconds it runs until Ctrl+C. Each line is "<pid> <message>",
flushed as it arrives; safe to run in the background before starting the game.
"""

from __future__ import annotations

import argparse
import ctypes
import sys
import time
from ctypes import wintypes

INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
PAGE_READWRITE = 0x04
FILE_MAP_READ = 0x0004
WAIT_OBJECT_0 = 0
WAIT_TIMEOUT = 0x102
BUFFER_SIZE = 4096

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

kernel32.CreateEventW.restype = wintypes.HANDLE
kernel32.CreateEventW.argtypes = [
    ctypes.c_void_p,
    wintypes.BOOL,
    wintypes.BOOL,
    wintypes.LPCWSTR,
]
kernel32.SetEvent.restype = wintypes.BOOL
kernel32.SetEvent.argtypes = [wintypes.HANDLE]
kernel32.WaitForSingleObject.restype = wintypes.DWORD
kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
kernel32.CreateFileMappingW.restype = wintypes.HANDLE
kernel32.CreateFileMappingW.argtypes = [
    wintypes.HANDLE,
    ctypes.c_void_p,
    wintypes.DWORD,
    wintypes.DWORD,
    wintypes.DWORD,
    wintypes.LPCWSTR,
]
kernel32.MapViewOfFile.restype = ctypes.c_void_p
kernel32.MapViewOfFile.argtypes = [
    wintypes.HANDLE,
    wintypes.DWORD,
    wintypes.DWORD,
    wintypes.DWORD,
    ctypes.c_size_t,
]
kernel32.UnmapViewOfFile.restype = wintypes.BOOL
kernel32.UnmapViewOfFile.argtypes = [ctypes.c_void_p]


def fail(message: str) -> None:
    print(f"capture-debug-output: {message}", file=sys.stderr)
    raise SystemExit(1)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--seconds", type=float, default=0, help="stop after N seconds (0 = Ctrl+C)")
    parser.add_argument("--out", help="also append every line to this file")
    args = parser.parse_args()

    ready = kernel32.CreateEventW(None, False, False, "DBWIN_BUFFER_READY")
    if not ready:
        fail(f"CreateEvent DBWIN_BUFFER_READY failed ({ctypes.get_last_error()})")
    data_ready = kernel32.CreateEventW(None, False, False, "DBWIN_DATA_READY")
    if not data_ready:
        fail(f"CreateEvent DBWIN_DATA_READY failed ({ctypes.get_last_error()})")
    mapping = kernel32.CreateFileMappingW(
        INVALID_HANDLE_VALUE, None, PAGE_READWRITE, 0, BUFFER_SIZE, "DBWIN_BUFFER"
    )
    if not mapping:
        fail(f"CreateFileMapping DBWIN_BUFFER failed ({ctypes.get_last_error()})")
    view = kernel32.MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, BUFFER_SIZE)
    if not view:
        fail(f"MapViewOfFile failed ({ctypes.get_last_error()})")

    out = open(args.out, "a", encoding="utf-8") if args.out else None
    print("capture-debug-output: listening (start the game now)", file=sys.stderr, flush=True)

    deadline = time.monotonic() + args.seconds if args.seconds > 0 else None
    try:
        while True:
            if deadline is not None and time.monotonic() >= deadline:
                break
            kernel32.SetEvent(ready)
            if kernel32.WaitForSingleObject(data_ready, 250) != WAIT_OBJECT_0:
                continue

            pid = ctypes.cast(view, ctypes.POINTER(wintypes.DWORD))[0]
            text = ctypes.string_at(view + 4, BUFFER_SIZE - 4).split(b"\0")[0]
            line = f"{pid} {text.decode('mbcs', 'replace')}"
            print(line, flush=True)
            if out is not None:
                out.write(line + "\n")
                out.flush()
    except KeyboardInterrupt:
        pass
    finally:
        if out is not None:
            out.close()
        kernel32.UnmapViewOfFile(view)
        kernel32.CloseHandle(mapping)
        kernel32.CloseHandle(data_ready)
        kernel32.CloseHandle(ready)

    print("capture-debug-output: done", file=sys.stderr, flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
