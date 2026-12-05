#!/bin/bash
# Builds apichain.exe (64-bit), apichain32.exe (32-bit) and apichain-arm64.exe (native ARM64, for arm64 Wines), the install check: tests/install/run.sh runs them.
#   tests/install/build.sh [OUTDIR]     (default: artifacts/build/install-test)
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
WS="$(cd "$HERE/../.." && pwd)"
OUT="${1:-$WS/artifacts/build/install-test}"
LLVM_MINGW="${LLVM_MINGW:-$WS/toolchain/llvm-mingw}"
mkdir -p "$OUT"
for target in x86_64:apichain i686:apichain32; do
    "$LLVM_MINGW/bin/${target%%:*}-w64-mingw32-clang" -O2 -Wall -o "$OUT/${target##*:}.exe" \
        "$HERE/apichain.c" "$HERE/apichain_d3d8.c" "$HERE/apichain_ddraw.c" -ldxgi -ld3d11 -ldxguid -luuid -luser32
done
"$LLVM_MINGW/bin/aarch64-w64-mingw32-clang" -O2 -Wall -o "$OUT/apichain-arm64.exe" \
    "$HERE/apichain.c" "$HERE/apichain_d3d8.c" "$HERE/apichain_ddraw.c" -ldxgi -ld3d11 -ldxguid -luuid -luser32
echo "$OUT/apichain.exe $OUT/apichain32.exe $OUT/apichain-arm64.exe"
