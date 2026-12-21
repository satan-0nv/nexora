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

# ---------------------------------------------------------------------------
# Hostile tree: values a malicious or broken kernel/firmware/sysroot could
# provide. Generated here (not stored) because it holds control characters and
# multi-megabyte lines. Tests run it under ASan/UBSan.
# ---------------------------------------------------------------------------
h="$dst/hostile"
esc=$'\033'
mkdir -p "$h/proc/sys/kernel" "$h/etc" "$h/usr/share/hwdata" "$h/sys/class/dmi/id" \
    "$h/sys/class/power_supply/BAT0" "$h/sys/class/power_supply/AC" \
    "$h/sys/devices/system/cpu/cpu0/topology" "$h/sys/devices/system/cpu/cpu0/cpufreq" \
    "$h/sys/bus/pci/devices/0000:00:01.0" "$h/sys/bus/pci/devices/0000:00:02.0" \
    "$h/sys/bus/pci/devices/0000:00:03.0"

# 2 MiB cpuinfo line without a newline, preceded by an escape-laden model name.
{
    printf 'processor\t: 0\nvendor_id\t: Evil%s[2JCPU\nmodel name\t: %s]0;pwned%s\\X\n' "$esc" "$esc" "$esc"
    # The tail of the over-long line looks like a new "processor" entry.
    printf 'flags\t\t: '
    head -c 1000 /dev/zero | tr '\0' 'A'
    printf 'processor\t: 7\n'
    head -c 2097152 /dev/zero | tr '\0' 'A'
} >"$h/proc/cpuinfo"
printf 'MemTotal: 99999999999999999999999 kB\nMemFree: 1 kB\n' >"$h/proc/meminfo"
printf 'evil%s[31mhost\nSECOND LINE\n' "$esc" >"$h/proc/sys/kernel/hostname"
printf '1e999 5\n' >"$h/proc/uptime"
printf 'PRETTY_NAME="Evil%s[2J OS"\n' "$esc" >"$h/etc/os-release"
printf '99999999999999999999\n' >"$h/sys/class/dmi/id/chassis_type"
printf 'Vendor\x07Bell\r\n' >"$h/sys/class/dmi/id/sys_vendor"

b="$h/sys/class/power_supply/BAT0"
printf 'Battery\n' >"$b/type"
printf '9223372036854775807\n' >"$b/energy_now"
printf '9223372036854775807\n' >"$b/energy_full"
printf '1\n' >"$b/energy_full_design"
printf '9223372036854775807\n' >"$b/voltage_min_design"
printf '9223372036854775807\n' >"$b/charge_now"
printf '4294967396\n' >"$b/capacity"
printf '4294967296\n' >"$b/cycle_count"
printf '9223372036854775807\n' >"$b/current_now"
printf 'Mains\n' >"$h/sys/class/power_supply/AC/type"
printf 'not-a-number\n' >"$h/sys/class/power_supply/AC/online"

c="$h/sys/devices/system/cpu/cpu0"
printf '%s\n' '-1' >"$c/topology/physical_package_id"
printf '99999999999999999999999\n' >"$c/topology/core_id"
printf 'garbage\n' >"$c/cpufreq/cpuinfo_min_freq"
printf '%s[2Jdriver\n' "$esc" >"$c/cpufreq/scaling_driver"

p="$h/sys/bus/pci/devices"
printf '0xzzzz\n' >"$p/0000:00:01.0/vendor"           # not hexadecimal
printf '0x8086\n' >"$p/0000:00:02.0/vendor"
printf '0x0001\n' >"$p/0000:00:02.0/device"
printf '0x030000\n' >"$p/0000:00:02.0/class"
printf 'DRIVER=%s[2Jdrv\n' "$esc" >"$p/0000:00:02.0/uevent"
printf '0x-1\n' >"$p/0000:00:03.0/vendor"              # negative must be rejected

# pci.ids with a 3 MiB line and control characters in a name.
{
    printf '8086  Intel%s[2J Corp\n\t0001  Dev%s]0;x\n' "$esc" "$esc"
    printf '9999  '
    head -c 3145728 /dev/zero | tr '\0' 'B'
    printf '\n\t0001  after long line\n'
} >"$h/usr/share/hwdata/pci.ids"

# ---------------------------------------------------------------------------
# "unknown-topology": 8 CPUs whose topology ids are -1 (unknown), as reported by
# some ARM / RISC-V / virtualised kernels.
# ---------------------------------------------------------------------------
u="$dst/unknown-topology"
mkdir -p "$u/proc"
for n in 0 1 2 3 4 5 6 7; do
    mkdir -p "$u/sys/devices/system/cpu/cpu$n/topology"
    printf '%s\n' '-1' >"$u/sys/devices/system/cpu/cpu$n/topology/physical_package_id"
    printf '%s\n' '-1' >"$u/sys/devices/system/cpu/cpu$n/topology/core_id"
    printf 'processor\t: %s\nmodel name\t: Virtual CPU\n\n' "$n" >>"$u/proc/cpuinfo"
done
