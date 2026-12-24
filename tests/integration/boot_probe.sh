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
    # What runs once everybody is calm: own share of memory in MB, user, program.
    for dir in /proc/[0-9]*; do
        mb="$(awk '/^Pss:/ { print int($2 / 1024) }' "$dir/smaps_rollup" 2>/dev/null)"
        [[ "${mb:-0}" -lt 2 ]] || echo "RUNS $mb $(stat -c %U "$dir") $(tr '\0' ' ' <"$dir/cmdline" 2>/dev/null | cut -c1-90)"
    done | sort -k2nr
    systemctl list-units --type=service --state=running --plain --no-legend | awk '{ print "SERVICE", $1 }'
    systemd-analyze blame --no-pager | head -n 14 | sed 's/^ */BLAME /'
    grep -E '^(Slab|SUnreclaim|KernelStack|PageTables|Percpu|Shmem|AnonPages|Mapped|VmallocUsed):' /proc/meminfo | sed 's/^/MEMINFO /'
    if [[ -d /sys/class/power_supply/BAT0 ]]; then
        say "battery $(cat /sys/class/power_supply/BAT0/{capacity,status} | tr '\n' ' ')"
        say "battery-desktop $(upower -i "$(upower -e | grep -m1 battery_BAT0)" | awk '$1 == "percentage:" { print $2 }')"
        say "battery-nexora $(nexora hardware | grep -m1 'BAT0:')"
        label=battery.label; kind=XFCE
        if pgrep -x plasmashell >/dev/null; then label=battery.percent; kind=KDE; fi
        say "battery-label $(timeout 30 systemd-run --user -M sam@.host --quiet --pipe --wait --setenv=XDG_CURRENT_DESKTOP="$kind" nexora-settings get "$label" 2>&1)"
    fi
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

    # Listens to what is shown on the desktop of sam, as the desktop itself does.
    systemd-run --user -M sam@.host --quiet --unit=seen dbus-monitor "interface='org.freedesktop.Notifications',member='Notify'"
    seen() { journalctl -b -o cat _SYSTEMD_USER_UNIT=seen.service | grep -c "string \"$1\""; }
    shown() { [[ "$(seen "$1")" != 0 ]]; }
    disks() { find /sys/block -name 'sd*' | wc -l; }
    one() { [[ "$(disks)" == 1 ]]; }
    none() { [[ "$(disks)" == 0 ]]; }
    stick() { nexora-security usb --machine | awk -F'\t' '/NX-0001/ { print $'"$1"' }'; }
    refused() { [[ "$(stick 3)" == 1 ]]; }
    as_sam() { runuser -u sam -- env HOME=/home/sam XDG_CONFIG_HOME=/home/sam/.config "$@"; }
    say "alerts-running $(pgrep -u sam -fxc '/usr/bin/nexora-security alerts watch')"
    say "alerts-memory $(for p in $(pgrep -u sam -f 'nexora-security alerts watch|^journalctl'); do awk '/^Pss:/ { print $2 }' "/proc/$p/smaps_rollup"; done | paste -sd+) kB"

    nexora-security usb on
    say usb-plug
    wait_for 25 refused; wait_for 10 shown 'Clé USB bloquée'; sleep 3
    say "usb-blocked stick=$(stick 3) disks=$(disks)"
    say "usb-keyboard $(grep -c 'QEMU USB Keyboard' /proc/bus/input/devices)"
    say "alerts-usb $(seen 'Clé USB bloquée')"
    key="$(stick 1)"
    nexora-security usb allow "$key"; wait_for 20 one; sleep 1
    say "usb-allowed disks=$(disks) read=$(head -c 6 /dev/sd?)"
    sleep 4; say usb-unplug; wait_for 25 none
    say usb-again; wait_for 25 one; sleep 3
    say "usb-back disks=$(disks)"
    # Same event as at start-up, for a disk that the system is using.
    mkfs.ext4 -q -F /dev/sd?; mkdir -p /run/stick; mount /dev/sd? /run/stick; touch /run/stick/file
    nexora-security usb forget "$key"
    udevadm trigger --action=add --settle --subsystem-match=usb; sleep 2
    say "usb-in-use disks=$(disks) files=$(find /run/stick -name file | wc -l)"
    umount /run/stick; udevadm trigger --action=add --settle --subsystem-match=usb; wait_for 10 none
    say "usb-forgotten disks=$(disks)"
    nexora-security usb off; wait_for 20 one
    say "usb-off disks=$(disks)"

    for _ in 1 2 3; do echo wrong | as_sam sudo -k -S true; done 2>/dev/null
    wait_for 10 shown 'Compte bloqué quelques minutes'
    say "alerts-locked $(seen 'Compte bloqué quelques minutes')"
    faillock --user sam --reset
    systemctl stop nexora-firewall.service; wait_for 10 shown 'Pare-feu éteint'
    say "alerts-firewall $(seen 'Pare-feu éteint')"
    systemctl start nexora-firewall.service
    useradd invite; wait_for 10 shown 'Nouveau compte créé'
    say "alerts-account $(seen 'Nouveau compte créé')"

    # A VPN that stops while nobody asked our tool: NetworkManager tells us. The
    # server does not exist, but a WireGuard tunnel comes up without it.
    random_key() { head -c 32 /dev/urandom | base64; }
    printf '[Interface]\nPrivateKey = %s\nAddress = 10.77.0.2/24\n[Peer]\nPublicKey = %s\nEndpoint = 203.0.113.9:51820\nAllowedIPs = 10.77.0.0/24\n' "$(random_key)" "$(random_key)" >/run/essai.conf
    timed() { [[ -n "$(ls /run/nexora-vpn 2>/dev/null)" ]]; }
    vpn_lost="Le VPN s'est coupé"
    nexora-vpn import /run/essai.conf
    nmcli --wait 10 connection up essai; wait_for 10 timed
    say "vpn-clock $(as_sam nexora-vpn status | grep -c '^Depuis')"
    nmcli --wait 10 connection down essai; wait_for 25 shown "$vpn_lost"
    say "alerts-vpn $(seen "$vpn_lost") $(journalctl -b -o cat _SYSTEMD_USER_UNIT=seen.service | grep -c 'passe maintenant sans protection')"
    nmcli --wait 10 connection up essai; wait_for 10 timed
    nexora-vpn down; sleep 12
    say "alerts-vpn-asked $(seen "$vpn_lost")"
    nexora-vpn remove essai
    say "alerts-history $(as_sam nexora-security alerts >/run/history; for word in 'Compte bloqué' 'Pare-feu' 'invite' 'Clé USB'; do grep -c "$word" /run/history; done | paste -sd' ')"
    sed 's/^/HISTORY /' /run/history
    systemctl restart nexora-firewall.service; sleep 6
    say "alerts-restart $(seen 'Pare-feu éteint')"
    runuser -u invite -- nexora-security alerts; say "alerts-other $?"
    as_sam nexora-security alerts off
    useradd second; sleep 4
    say "alerts-silent $(( $(seen 'Nouveau compte créé') - 1 ))"
    as_sam nexora-security alerts on
    say alerts-done; sleep 4

    settings="@SETTINGS@"
    if [[ -n "$settings" ]]; then
        base64 -d <<<"$settings" >/run/settings.sh
        desk() { timeout "$1" systemd-run --user -M sam@.host --quiet --pipe --wait --setenv=XDG_CURRENT_DESKTOP=KDE "${@:2}" 2>&1; }
        systemd-run --user -M sam@.host --quiet --setenv=XDG_CURRENT_DESKTOP=KDE --unit=window nexora-settings-center look
        sleep 8; say settings-window; sleep 5
        systemctl --user -M sam@.host stop window
        desk 300 bash /run/settings.sh; say "settings-code $?"
        where() { desk 20 busctl --user call org.kde.plasmashell /PlasmaShell org.kde.PlasmaShell evaluateScript s 'print(panels()[0].location)' | cut -d'"' -f2; }
        desk 20 nexora-settings set bar.place top; top="$(where)"
        desk 20 nexora-settings set bar.place bottom; say "settings-bar $top $(where)"
        desk 60 nexora-settings set look.style mac; mac=$?
        sleep 10; say settings-mac; sleep 6
        desk 60 nexora-settings set look.style nexora; code=$?; sleep 5
        say "settings-style $mac $code plasma=$(pgrep -u sam -xc plasmashell)"
        say settings-done
    fi

    if id sam >/dev/null 2>&1; then
        kind="$([[ "$(cat /etc/nexora/edition.conf)" == *full* ]] && echo KDE || echo XFCE)"
        login_as_sam() { timeout 40 systemd-run --user -M sam@.host --quiet --pipe --wait --setenv=XDG_CURRENT_DESKTOP="$kind" nexora-settings "$@" 2>&1; }
        before="$(nexora-login list | sha256sum)"
        # The password window opens and nobody answers: 124 is the time limit.
        login_as_sam set login.color '#c03080' >/dev/null; code=$?
        say "login-refused $code $([[ "$(nexora-login list | sha256sum)" == "$before" ]] && echo same)"
        # Nobody can type the password in the window here: this says yes for sam.
        printf 'polkit.addRule(function(a, s) { if (a.id == "org.nexora.login.manage" && s.user == "sam") return polkit.Result.YES; });\n' >/etc/polkit-1/rules.d/10-test.rules
        sleep 3
        login_as_sam set login.color '#c03080'; say "login-color $? $(login_as_sam get login.color)"
        login_as_sam set login.size 14; say "login-size $? $(login_as_sam get login.size)"
        systemctl restart display-manager.service; sleep 18; say login-look-color; sleep 5
        # As root from here: the session of sam ended with its screen.
        nexora-login picture </usr/share/backgrounds/nexora/nexora-ocean.jpg; say "login-picture $? $(stat -c '%a %U' "$(nexora-login get wallpaper)") $(cmp "$(nexora-login get wallpaper)" /usr/share/backgrounds/nexora/nexora-ocean.jpg && echo same)"
        systemctl restart display-manager.service; sleep 18; say login-look-picture; sleep 5
        nexora-login picture </etc/shadow; say "login-secret $?"
        nexora-login set color '#12345'; say "login-bad $?"
        nexora-login reset all; say "login-reset $? $([[ "$(nexora-login list | sha256sum)" == "$before" ]] && echo same) $(systemctl is-active display-manager.service)"
        say login-done
    fi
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
