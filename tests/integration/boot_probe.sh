# Runs inside the virtual machine of boot_vm.sh, as root. The disk image is not
# modified: systemd receives this script from the virtual machine at start-up.
exec >/dev/ttyS0 2>&1
say() { printf 'PROBE %s\n' "$*"; }
wait_for() { local n="$1"; shift; while (( n-- )); do if "$@" >/dev/null 2>&1; then return 0; fi; sleep 1; done; return 1; }

# The boot menu of the ISO also writes there, without ending its line.
printf '\n\n'
# The live system starts its login screen without the usual second name.
login_screen() { systemctl is-active display-manager.service lightdm.service sddm.service | grep -x active; }
wait_for 90 login_screen
sleep 12
say "login-screen $(login_screen | head -n1)"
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

# sam: installed system; nexora-live: live system, which logs in by itself.
session() { loginctl list-sessions --no-legend | grep -E '\b(sam|nexora-live)\b' | grep -qw seat0; }
if wait_for 90 session; then
    sleep 60
    say "desktop $(pgrep -x 'xfce4-panel|plasmashell' | wc -l)"
    say "memory-used $(awk '/^MemTotal/ { t = $2 } /^MemAvailable/ { a = $2 } END { print int((t - a) / 1024) }' /proc/meminfo) MB, huge pages $(awk '/^AnonHugePages/ { print int($2 / 1024) }' /proc/meminfo) MB"
    say "failed-user $(systemctl --user -M sam@ --failed --plain --no-legend 2>/dev/null | awk '{ print $1 }' | tr '\n' ' ')"
else
    say "desktop 0"
fi
say look-now
sleep 8

# The security window reads everything without a password, and changes nothing
# without one. The question stays open on the screen: nobody answers it.
if id sam >/dev/null 2>&1; then
    in_session() { timeout 12 systemd-run --user -M sam@.host --quiet --pipe --wait "$@" 2>&1; }
    say "security-read $(in_session pkexec /usr/bin/nexora-security status --machine | grep -c $'^[a-z]*\t')"
    in_session pkexec /usr/bin/nexora-security firewall off >/run/write.txt
    head -n 3 /run/write.txt; pkill -x pkexec
    say "security-write $(systemctl is-active nexora-firewall.service)"
fi

# A program that uses more memory than it gets, in pages that compress like
# ordinary data: 500 MB of real memory for 1200 MB, the rest goes to the swap.
measure="@MEASURE@"
if [[ "$measure" == 1 ]]; then
    systemctl stop earlyoom.service display-manager.service; sleep 5
    cat >/run/fill.pl <<'PERL'
use strict; use Time::HiRes qw(time);
my $mb = 1200;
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
        say "measure zswap=$mode $(systemd-run --quiet --pipe --wait -p MemoryMax=500M -p RuntimeMaxSec=90 perl /run/fill.pl || echo "stopped, code $?")"
    done
fi
say finished
systemctl poweroff
