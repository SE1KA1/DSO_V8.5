#!/usr/bin/env bash
# Build every Exp/LabXX with the shared GCC Makefile baseline.
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
fail=0
built=0

if ! command -v arm-none-eabi-gcc >/dev/null 2>&1; then
    echo "ERROR: arm-none-eabi-gcc not found" >&2
    exit 2
fi

gcc_major="$(arm-none-eabi-gcc -dumpversion 2>/dev/null | cut -d. -f1)"
if [ -z "$gcc_major" ] || [ "$gcc_major" -lt 9 ]; then
    echo "ERROR: arm-none-eabi-gcc ${gcc_major:-?}.x is too old; need GCC 9+" >&2
    echo "       Ubuntu 20.04+: sudo apt install gcc-arm-none-eabi libnewlib-arm-none-eabi" >&2
    exit 2
fi

for mk in "$ROOT"/Lab[0-9][0-9]_*/Makefile; do
    [ -f "$mk" ] || continue
    lab="$(dirname "$mk")"
    echo "===== $(basename "$lab") ====="
    if make -C "$lab" clean all; then
        built=$((built + 1))
    else
        fail=$((fail + 1))
    fi
done

echo "built=${built} failed=${fail}"
[ "$fail" -eq 0 ]
