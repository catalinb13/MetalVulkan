#!/bin/bash
# Build and run the native MoltenVK GPU tests against a MoltenVK build (needs a Mac with an Apple GPU).
#   tests/vk/run.sh [out-dir]        MVK=<dir with libMoltenVK.dylib> (default artifacts/mvk-new)
# A test passes when it exits 0; each one's last line is printed. Exits 1 if any fails.
# VK_TEST_SKIP="name ..." skips tests by name (for GPUs that lack what they test); VK_TEST_ONLY="name ..." runs only those.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
WS="$(cd "$HERE/../.." && pwd)"
OUT="${1:-$WS/artifacts/build/vk-tests}"
export MVK="${MVK:-$WS/artifacts/mvk-new}"
log="$("$HERE/build.sh" "$OUT" 2>&1)" || { printf '%s\n' "$log"; exit 1; }
failed=0
for src in "$HERE"/*.c; do
    name="$(basename "$src" .c)"
    case " ${VK_TEST_SKIP:-} " in *" $name "*) printf '%-14s skip\n' "$name"; continue ;; esac
    if [ -n "${VK_TEST_ONLY:-}" ]; then
        case " $VK_TEST_ONLY " in *" $name "*) ;; *) continue ;; esac
    fi
    # Compute tests take their shader; the others find theirs in the folder.
    arg="$OUT"
    [ -f "$OUT/${name}_comp.spv" ] && arg="$OUT/${name}_comp.spv"
    out="$(cd "$OUT" && DYLD_LIBRARY_PATH="$MVK" ./"$name" "$arg" 2>&1)"
    rc=$?
    if [ $rc -eq 0 ]; then
        printf '%-14s ok    %s\n' "$name" "$(printf '%s\n' "$out" | tail -1 | cut -c1-70)"
    else
        printf '%-14s FAIL  rc=%d %s\n' "$name" $rc "$(printf '%s\n' "$out" | tail -1 | cut -c1-70)"
        failed=1
    fi
done
exit $failed
