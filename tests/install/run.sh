#!/bin/bash
# Checks an install of MetalVulkan (install/install-metalvulkan.sh) in a Wine prefix or a CrossOver bottle, from
# Direct3D 12 down to DirectDraw, 64- and 32-bit, with the programs running as a user starts them (no launcher, no
# MetalVulkan environment):
#
#   apichain       which DLL each API runs on, and D3D12's feature level (12_2 wanted)
#   d3d12test      VKD3D-Proton's functional tests (tests/d3d12), with readback
#   d3d11_draw, d3d9_draw, ddraw_draw (D3D7 to 3)    DXVK's and d7vk's rendering tests, with readback
#   d3d11_smoke, d3d9_smoke, d3d8_smoke              a window and a swap chain, presenting frames
#
#   tests/install/run.sh --wine WINE --prefix DIR | --bottle NAME [--crossover APP]  [--tests DIR] [--out DIR]
#
#   --wine         the Wine's bin/wine
#   --tests DIR    the test programs: tests/install/build.sh's output (default: artifacts/build/install-test), with
#                  Microsoft's shader compilers (d3dcompiler_47, dxcompiler, dxil) for the tests in compilers64/; the
#                  tests compile their shaders at run time, which Wine's own d3dcompiler_47 can't all do
#   --out DIR      the logs (default: a new directory under the scratch dir)
# Prints one PASS or FAIL line per program and a summary; exits with the number of failed programs.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
WS="$(cd "$HERE/../.." && pwd)"
TESTS="$WS/artifacts/build/install-test"
WINE_BIN=""; PREFIX=""; BOTTLE=""; CX_APP="/Applications/CrossOver.app"; OUT=""
while [ $# -gt 0 ]; do
    case "$1" in
        --wine) WINE_BIN="$2"; shift 2 ;;
        --prefix) PREFIX="$2"; shift 2 ;;
        --bottle) BOTTLE="$2"; shift 2 ;;
        --crossover) CX_APP="$2"; shift 2 ;;
        --tests) TESTS="$2"; shift 2 ;;
        --out) OUT="$2"; shift 2 ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
done
OUT="${OUT:-${TMPDIR:-/tmp}/metalvulkan-install-test-$(date +%Y%m%d-%H%M%S)}"
mkdir -p "$OUT" "$OUT/stage"
# Nothing from this shell may point Vulkan at a MoltenVK: the install has to do that itself
unset VK_DRIVER_FILES VK_ICD_FILENAMES VK_ADD_DRIVER_FILES DYLD_LIBRARY_PATH DYLD_FALLBACK_LIBRARY_PATH CX_LIBVULKAN \
      MVK_CONFIG_ENABLE_EXPERIMENTAL_RAY_TRACING WINEDLLOVERRIDES WINEDLLPATH
export WINEDEBUG=-all MVK_CONFIG_LOG_LEVEL=0

# The programs run from a staging directory, with the shader compilers beside the 64-bit ones
cp "$TESTS"/*.exe "$OUT/stage/"
cp "$TESTS"/compilers64/*.dll "$OUT/stage/" 2>/dev/null || echo "note: no compilers64/ in $TESTS: shader tests use Wine's compiler"

if [ -n "$BOTTLE" ]; then
    CX="$CX_APP/Contents/SharedSupport/CrossOver"
    # CrossOver's wine script ignores WINEDLLOVERRIDES; it takes --dll
    wine_run() { (cd "$OUT/stage" && timeout 900 "$CX/bin/wine" --bottle "$BOTTLE" --wait-children \
        --dll d3dcompiler_47=n,b "$OUT/stage/$1" "${@:2}"); }
    kill_wine() { "$CX/bin/wine" --bottle "$BOTTLE" --wait-children wineserver -k >/dev/null 2>&1 || true; }
else
    [ -x "$WINE_BIN" ] && [ -d "$PREFIX" ] || { echo "pass --wine BIN --prefix DIR, or --bottle NAME" >&2; exit 2; }
    wine_run() { (cd "$OUT/stage" && WINEPREFIX="$PREFIX" WINEDLLOVERRIDES="d3dcompiler_47=n,b" \
        timeout 900 "$WINE_BIN" "$@"); }
    kill_wine() { WINEPREFIX="$PREFIX" "$(dirname "$WINE_BIN")/wineserver" -k >/dev/null 2>&1 || true; }
fi

failed=0
check() {   # check <name> <summary regex> <program> [args...]: passes when the program exits 0
    local name="$1" summary="$2" log="$OUT/$1.log" rc; shift 2
    wine_run "$@" >"$log" 2>&1
    rc=$?
    kill_wine
    tr -d '\r' < "$log" > "$log.txt" && mv "$log.txt" "$log"
    if [ $rc = 0 ]; then
        printf 'PASS %-22s %s\n' "$name" "$(grep -E "$summary" "$log" | tail -1 | cut -c1-90)"
    else
        printf 'FAIL %-22s exit %s: %s\n' "$name" "$rc" "$(grep -E 'FAIL|failed|rror' "$log" | head -3 | tr '\n' ' ' | cut -c1-150)"
        failed=$((failed + 1))
    fi
}

check apichain              'failed'          apichain.exe
grep -E '^(PASS|FAIL) d3d12|metalvulkan.dll:' "$OUT/apichain.log" | sed 's/^/     /'
check apichain32            'failed'          apichain32.exe
check d3d12test             'test\(s\) failed' d3d12test.exe
for t in draw depth_clip pipeline_stats stream_output geometry_shader d3d11on12; do
    check "d3d11_draw $t"   'PASS'            d3d11_draw.exe "$t"
done
check d3d9_draw64           'PASS'            d3d9_draw64.exe all
check d3d9_draw32           'PASS'            d3d9_draw32.exe all
check ddraw_draw64          'PASS'            ddraw_draw64.exe all
check ddraw_draw32          'PASS'            ddraw_draw32.exe all
check d3d11_smoke64         'fps|frames|OK'   d3d11_smoke64.exe 120
check d3d11_smoke32         'fps|frames|OK'   d3d11_smoke32.exe 120
check d3d9_smoke64          'fps|frames|OK'   d3d9_smoke64.exe 120
check d3d9_smoke32          'fps|frames|OK'   d3d9_smoke32.exe 120
check d3d8_smoke32          'fps|frames|OK'   d3d8_smoke32.exe 120
echo "$failed failed; logs in $OUT"
exit $failed
