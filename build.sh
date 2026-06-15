#!/usr/bin/env bash
# Build Nudge.exe (Windows x64) from Linux using the Zig toolchain.
# Usage: ./build.sh        (expects zig at ~/.local/zig/zig, or set $ZIG)
set -euo pipefail

ZIG="${ZIG:-$HOME/.local/zig/zig}"
ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"
mkdir -p dist

echo "==> regenerating icons"
python3 tools/make_icon.py

echo "==> compiling resources (icon + manifest + version info)"
( cd src && "$ZIG" rc /fo "../dist/nudge.res" nudge.rc )

echo "==> compiling + linking Nudge.exe"
"$ZIG" cc -target x86_64-windows-gnu -O2 -s \
    -Wl,--subsystem,windows \
    -o dist/Nudge.exe \
    src/nudge.c dist/nudge.res \
    -luser32 -lshell32 -ladvapi32

echo "==> done: $(ls -l dist/Nudge.exe | awk '{print $5}') bytes  ->  dist/Nudge.exe"
