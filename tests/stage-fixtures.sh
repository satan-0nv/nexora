#!/usr/bin/env bash
# Copies the fixture trees to a build directory and restores the ':' characters
# of PCI slot names ("0000+00+02.0" -> "0000:00:02.0").
#
# The repository stores PCI slots with '+' because ':' is not a legal file name
# character on Windows, where the project is also edited and cloned.
set -euo pipefail

src="$1"
dst="$2"

rm -rf -- "$dst"
mkdir -p -- "$dst"
cp -a -- "$src/." "$dst/"

find "$dst" -path '*/sys/bus/pci/devices/*+*' -prune -print0 |
    while IFS= read -r -d '' dir; do
        base="$(basename -- "$dir")"
        mv -- "$dir" "$(dirname -- "$dir")/${base//+/:}"
    done

# Empty directories are not tracked by git but sysfs has them.
mkdir -p -- "$dst/laptop/sys/devices/system/cpu/cpufreq" "$dst/laptop/sys/devices/system/cpu/cpuidle"
