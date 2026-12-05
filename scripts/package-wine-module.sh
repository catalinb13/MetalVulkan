#!/bin/bash
# Packages MetalVulkan's Wine module (scripts/build-shim.sh) with the installer for Wines other than MetalSharp's,
# as the release's metalvulkan-wine-<version> package:
#
#   metalvulkan-wine-<version>/
#     install-metalvulkan.sh                       installs MetalVulkan into a Wine prefix or a CrossOver bottle
#     lib/wine/x86_64-windows/metalvulkan.dll      the module, as Wine's lib/wine lays it out
#     lib/wine/i386-windows/metalvulkan.dll
#     lib/wine/aarch64-windows/metalvulkan.dll     ARM64X, for arm64 Wines (CrossOver 27 Preview's arm64 bottles)
#     lib/wine/x86_64-unix/metalvulkan.so
#     lib/wine/aarch64-unix/metalvulkan.so
#     LICENSE, VERSION, SHA256SUMS
#
#   scripts/package-wine-module.sh VERSION [DIST] [MODULE]
#     DIST      where the .tar.zst goes (default: dist); the extracted package is left beside it
#     MODULE    scripts/build-shim.sh's output (default: artifacts/build/metalvulkan-shim)
set -euo pipefail
WS="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="${1:?usage: package-wine-module.sh VERSION [DIST] [MODULE]}"
DIST="${2:-$WS/dist}"
MODULE="${3:-$WS/artifacts/build/metalvulkan-shim}"
NAME="metalvulkan-wine-$VERSION"
ROOT="$DIST/$NAME"

rm -rf "$ROOT"
mkdir -p "$ROOT/lib/wine"
for f in x86_64-windows/metalvulkan.dll i386-windows/metalvulkan.dll aarch64-windows/metalvulkan.dll \
         x86_64-unix/metalvulkan.so aarch64-unix/metalvulkan.so; do
    [ -f "$MODULE/$f" ] || { echo "missing $MODULE/$f: run scripts/build-shim.sh" >&2; exit 1; }
    mkdir -p "$ROOT/lib/wine/$(dirname "$f")"
    cp "$MODULE/$f" "$ROOT/lib/wine/$f"
done
cp "$WS/install/install-metalvulkan.sh" "$ROOT/"
cp "$WS/LICENSE" "$ROOT/LICENSE"
echo "$VERSION" > "$ROOT/VERSION"
(cd "$ROOT" && find . -type f ! -name SHA256SUMS | LC_ALL=C sort | xargs shasum -a 256 > SHA256SUMS)
tar -C "$DIST" -cf - "$NAME" | zstd -19 -q -f -o "$DIST/$NAME.tar.zst"
echo "$DIST/$NAME.tar.zst"
