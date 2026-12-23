#!/usr/bin/env bash
# First and only program of the test machine: measures, prints, powers off.
export PATH=/usr/bin LC_ALL=C
b=/bench/kernel_bench
say() { printf '\nBENCH %s\n' "$*"; }
finish() { sync; echo o >/proc/sysrq-trigger; sleep 30; }
trap finish EXIT
say "boot s=$(cut -d' ' -f1 /proc/uptime)"
mountpoint -q /tmp || mount -t tmpfs tmpfs /tmp
mountpoint -q /sys/fs/cgroup || mount -t cgroup2 none /sys/fs/cgroup
say "kernel $(uname -r)"
sleep 2
say "memory available_mb=$(awk '/MemAvailable/ { printf "%.1f", $2 / 1024 }' /proc/meminfo)"

# Same settings as an installed NEXORA.
sysctl -qp /bench/90-nexora.conf
echo N >/sys/module/zswap/parameters/enabled
modprobe zram num_devices=1
echo zstd >/sys/block/zram0/comp_algorithm
echo 1500M >/sys/block/zram0/disksize
mkswap /dev/zram0 >/dev/null && swapon -p 100 /dev/zram0
say "settings zswap=$(cat /sys/module/zswap/parameters/enabled) swappiness=$(cat /proc/sys/vm/swappiness) autogroup=$(cat /proc/sys/kernel/sched_autogroup_enabled) swaps=$(grep -c zram /proc/swaps)"

compile() { seq "$1" | xargs -P "$2" -I{} gcc -O2 -c /bench/kernel_bench.c -o /tmp/{}.o; }
load_end() { kill -KILL -- "-$1" 2>/dev/null; wait "$1" 2>/dev/null; sleep 0.5; }
compile 4 2 # warms the caches up

say "frames_idle $($b frames 4)"

# setsid: like another program of the desktop. Without: same program or same terminal.
setsid $b hog 4 & load=$!
sleep 0.5; say "frames_busy_other $(setsid -w $b frames 8)"; load_end "$load"

say "frames_busy_same $(setsid -w bash -c "$b hog 4 >/dev/null & sleep 0.5; $b frames 8" 2>/dev/null)"; pkill -KILL -x kernel_bench; sleep 0.5

export -f compile
setsid bash -c 'while :; do compile 40 4; done' & load=$!
sleep 0.5; say "frames_compile $(setsid -w $b frames 8)"; load_end "$load"

start=$EPOCHREALTIME; compile 60 2; end=$EPOCHREALTIME
say "compile s=$(awk "BEGIN { printf \"%.3f\", $end - $start }")"
say "pipe $($b pipe 4)"
say "spawn $($b spawn 4)"

echo +memory >/sys/fs/cgroup/cgroup.subtree_control
mkdir /sys/fs/cgroup/full
echo 500M >/sys/fs/cgroup/full/memory.max
# shellcheck disable=SC2016 # expanded by the inner shell
setsid bash -c 'echo $$ >/sys/fs/cgroup/full/cgroup.procs; exec timeout 60 /bench/kernel_bench mem 1200 3' >/tmp/mem & load=$!
say "frames_memory $(setsid -w $b frames 5)"
wait "$load"; say "memory_full code=$? $(cat /tmp/mem)"
say "end ok=1"
