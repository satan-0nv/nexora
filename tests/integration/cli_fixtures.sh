#!/usr/bin/env bash
# Runs the real `nexora` binary against fixture trees and checks its output.
set -euo pipefail

nexora="$1"
fixtures="$2"
failed=0

check() {
    local description="$1" pattern="$2" output="$3"
    if grep -Eq -- "$pattern" <<<"$output"; then
        printf 'ok   %s\n' "$description"
    else
        printf 'FAIL %s (pattern: %s)\n' "$description" "$pattern" >&2
        printf '%s\n' "$output" >&2
        failed=1
    fi
}

run() {
    local fixture="$1"
    shift
    NEXORA_SYSROOT="$fixtures/$fixture" "$nexora" "$@"
}

out="$(run laptop hardware)"
check 'laptop: CPU model' 'i7-1260P' "$out"
check 'laptop: 2 cores / 4 threads' '2 cores, 4 threads' "$out"
check 'laptop: both GPUs listed' 'GeForce RTX 3060' "$out"
check 'laptop: iGPU named' 'Iris Xe Graphics' "$out"
check 'laptop: battery state' 'BAT0: +63%, discharging, health 87%' "$out"
check 'laptop: AC offline' 'AC adapter: offline' "$out"
if grep -q hidpp <<<"$out"; then
    echo 'FAIL peripheral battery listed as system battery' >&2
    failed=1
fi

out="$(run laptop hardware --json)"
check 'json: starts as an object' '^\{"cpu":\{' "$out"
check 'json: battery capacity' '"capacity_pct":63' "$out"
check 'json: ends as an object' '\}$' "$out"

out="$(run desktop hardware)"
check 'desktop: no battery' 'Battery: +none' "$out"
check 'desktop: no GPU' 'none detected' "$out"

out="$(run bare hardware)"
check 'bare: still exits cleanly and reports the missing CPU info' 'not available' "$out"

out="$(run laptop system)"
check 'system: machine model' 'LENOVO ThinkPad X1 \(Notebook\)' "$out"

# Hostile data must never reach the terminal as control characters.
for command in hardware system; do
    out="$(run hostile "$command")"
    if grep -q "$(printf '\033')" <<<"$out" || grep -q "$(printf '\007')" <<<"$out"; then
        echo "FAIL hostile $command output contains control characters" >&2
        failed=1
    else
        printf 'ok   hostile %s output has no escape sequences\n' "$command"
    fi
done

# Argument errors must fail, not silently succeed.
if run laptop hardware --nope 2>/dev/null; then
    echo 'FAIL unknown option accepted' >&2
    failed=1
fi
if "$nexora" frobnicate 2>/dev/null; then
    echo 'FAIL unknown command accepted' >&2
    failed=1
fi
rc=0
"$nexora" performance turbo 2>/dev/null || rc=$?
if [[ "$rc" -ne 2 ]]; then
    echo "FAIL unknown profile should exit 2, got $rc" >&2
    failed=1
fi

exit "$failed"
