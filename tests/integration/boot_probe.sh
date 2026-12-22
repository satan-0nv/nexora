#!/usr/bin/env bash
# Runs inside the virtual machine of boot_vm.sh, as root. The disk image is not
# modified: systemd receives this script from the virtual machine at start-up.
exec >/dev/ttyS0 2>&1
say() { printf 'PROBE %s\n' "$*"; }
wait_for() { local n="$1"; shift; while (( n-- )); do if "$@" >/dev/null 2>&1; then return 0; fi; sleep 1; done; return 1; }

wait_for 90 systemctl is-active display-manager.service
sleep 12
say "login-screen $(systemctl is-active display-manager.service)"
say "graphical $(systemctl is-active graphical.target)"
say "kernel $(uname -r)"
say "cmdline $(cat /proc/cmdline)"
say "splash $(journalctl -b -o cat -u plymouth-start.service | grep -c Started) device $(journalctl -b -o cat -u plymouth-start.service | tail -n1)"
say "failed $(systemctl --failed --plain --no-legend | awk '{ print $1 }' | tr '\n' ' ')"
say "zswap $(cat /sys/module/zswap/parameters/enabled)"
say "swap $(swapon --show=NAME,SIZE --noheadings | tr '\n' ' ')"
say "hugepages $(cat /sys/kernel/mm/transparent_hugepage/enabled)"
say "time $(systemd-analyze time | head -n1)"
say "cycles $(journalctl -b -o cat | grep -c 'ordering cycle')"
# The native tool, the real power-profiles-daemon and the system bus.
before="$(powerprofilesctl get)"
nexora performance power-saver; say "power-saver $(powerprofilesctl get)"
nexora performance balanced; say "balanced $(powerprofilesctl get)"
nexora performance "$before"
say "auto-performance $(systemctl show -P Result nexora-auto-performance.service) $(systemctl show -P ExecMainStatus nexora-auto-performance.service)"
nexora hardware | head -n 12 | sed 's/^/HARDWARE /'
journalctl -b -p err -o cat --no-pager | sort | uniq -c | sort -rn | head -n 25 | sed 's/^/ERROR /'
say ready-for-login

session() { loginctl list-sessions --no-legend | grep -w sam | grep -qw seat0; }
if wait_for 90 session; then
    sleep 60
    say "desktop $(pgrep -u sam -x 'xfce4-panel|plasmashell' | wc -l)"
    say "memory-used $(awk '/^MemTotal/ { t = $2 } /^MemAvailable/ { a = $2 } END { print int((t - a) / 1024) }' /proc/meminfo) MB, huge pages $(awk '/^AnonHugePages/ { print int($2 / 1024) }' /proc/meminfo) MB"
    say "failed-user $(systemctl --user -M sam@ --failed --plain --no-legend 2>/dev/null | awk '{ print $1 }' | tr '\n' ' ')"
else
    say "desktop 0"
fi
say look-now
sleep 8

# More memory than the PC has, in pages that compress like ordinary data.
if [[ "@MEASURE@" == 1 ]]; then
    systemctl stop earlyoom.service display-manager.service; sleep 5
    cat >/run/fill.pl <<'PERL'
use strict; use Time::HiRes qw(time);
my ($total) = `cat /proc/meminfo` =~ /MemTotal:\s+(\d+)/; my $mb = int($total / 1024 * 1.35);
srand(7); my @words = map { join '', map { chr(97 + int rand 26) } 1 .. 3 + int rand 8 } 1 .. 4000;
my @models = map { my $s = ''; $s .= $words[rand @words] . ' ' while length $s < 1048576; substr($s, 0, 1048576) } 1 .. 24;
my $start = time; my @memory;
for my $i (0 .. $mb - 1) { my $b = $models[$i % 24]; substr($b, $_ * 4096, 8) = pack('NN', $i, $_) for 0 .. 255; push @memory, $b; }
my $filled = time; my $sum = 0;
for (1 .. 60000) { $sum += ord substr($memory[rand @memory], int(rand 256) * 4096, 1); }
my @t = times; printf "fill %.1f s, 60000 random reads %.1f s, processor time in the kernel %.1f s\n", $filled - $start, time - $filled, $t[1];
PERL
    for mode in N Y N Y; do
        echo "$mode" >/sys/module/zswap/parameters/enabled
        swapoff -a; swapon -a 2>/dev/null; systemctl restart systemd-zram-setup@zram0.service; swapon --show --noheadings >/dev/null
        say "measure zswap=$mode $(timeout 200 perl /run/fill.pl || echo "stopped, code $?")"
    done
fi
say done
systemctl poweroff
