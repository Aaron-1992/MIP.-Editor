#!/usr/bin/env bash
# Build MIPEditor.exe for 64-bit Windows.
# Requires either MinGW-w64 (recommended) or Zig (ZIG=/path/to/zig).
set -euo pipefail

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"
OUTPUT="${OUTPUT:-$ROOT/dist/MIPEditor.exe}"
mkdir -p "$BUILD_DIR" "$(dirname -- "$OUTPUT")"

USE_ZIG=0
if [[ -n "${ZIG:-}" ]]; then
    USE_ZIG=1
elif command -v x86_64-w64-mingw32-g++ >/dev/null 2>&1 && \
     command -v x86_64-w64-mingw32-windres >/dev/null 2>&1; then
    USE_ZIG=0
elif command -v zig >/dev/null 2>&1; then
    ZIG="zig"
    USE_ZIG=1
else
    echo "No Windows cross-compiler found." >&2
    echo "Install MinGW-w64, or set ZIG=/path/to/zig." >&2
    exit 1
fi

if [[ "$USE_ZIG" -eq 1 ]]; then
    ZIG_BIN="$ZIG"
    echo "Using Zig: $ZIG_BIN"
    "$ZIG_BIN" rc -i "$ROOT" "$ROOT/res.rc" "$BUILD_DIR/res.o"
    "$ZIG_BIN" c++ -target x86_64-windows-gnu -O2 -I"$ROOT" \
        -c "$ROOT/mipeditor.cpp" -o "$BUILD_DIR/mipeditor.o"
    "$ZIG_BIN" c++ -target x86_64-windows-gnu \
        "$BUILD_DIR/mipeditor.o" "$BUILD_DIR/res.o" -o "$OUTPUT" \
        -static -Wl,--subsystem,windows \
        -lgdiplus -luxtheme -lcomdlg32 -lgdi32 -luser32 -lkernel32 -lshell32
else
    echo "Using MinGW-w64"
    x86_64-w64-mingw32-windres -I"$ROOT" "$ROOT/res.rc" -O coff -o "$BUILD_DIR/res.o"
    x86_64-w64-mingw32-g++ -std=c++17 -O2 -mwindows -I"$ROOT" \
        "$ROOT/mipeditor.cpp" "$BUILD_DIR/res.o" -o "$OUTPUT" \
        -lgdiplus -luxtheme -lcomdlg32 -lgdi32 -luser32 -lkernel32 -lshell32
fi

echo "Built $OUTPUT"
