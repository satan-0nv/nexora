# Starts the real Plasma shell with the NEXORA layout, in a screen that nobody
# sees, and checks what the settings change in it. Much quicker than a boot.
set -uo pipefail
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
shots="${1:-/tmp/shots}"
mkdir -p "$shots"; chmod 777 "$shots"
failed=0
check() {
    local start=$SECONDS
    if out="$(eval "$2" 2>&1)"; then echo "ok   plasma: $1 ($((SECONDS - start)) s)"; else echo "FAIL plasma: $1"; head -n 20 <<<"$out"; failed=1; fi
}
until_true() { local end=$((SECONDS + $1)); until eval "$2"; do (( SECONDS < end )) || return 1; sleep 1; done; }

echo "::group::Install"
pacman -Syu --noconfirm --needed base-devel meson gtk3 vte3 clang libbpf networkmanager polkit libutempter plasma-desktop powerdevil kwin ttf-dejavu >/dev/null || exit 1
useradd -m builder; useradd -m sam
cp -r "$src" /home/builder/src && chown -R builder: /home/builder/src
runuser -u builder -- bash -c 'cd /home/builder/src/packaging/apps && PKGDEST=/tmp makepkg --force --nodeps --nocheck' || exit 1
pacman -U --noconfirm --assume-installed nexora /tmp/nexora-apps-*.pkg.tar.zst >/dev/null || pacman -Udd --noconfirm /tmp/nexora-apps-*.pkg.tar.zst || exit 1
cp -r "$src/profile/layers/plasma/airootfs/usr/share/plasma" /usr/share/
echo "::endgroup::"

# The tray shows the battery when the power service of Plasma is there. In a
# container there is no battery to serve, so the name alone is taken.
cat >/tmp/session.sh <<'SESSION'
echo "$DBUS_SESSION_BUS_ADDRESS" >/tmp/bus
dbus-test-tool black-hole --session --name=org.kde.Solid.PowerManagement &
kwriteconfig6 --file kdeglobals --group KDE --key LookAndFeelPackage org.nexora.desktop
# Without the window manager of Plasma there is no screen to put a panel on.
env -u WAYLAND_DISPLAY -u QT_QPA_PLATFORM kwin_wayland --virtual --width 1280 --height 800 --no-lockscreen --exit-with-session "plasmashell --no-respawn" >/tmp/plasma.log 2>&1
echo "--- ended: $?" >>/tmp/plasma.log
SESSION
mkdir -p /tmp/run-sam; chown sam: /tmp/run-sam; chmod 700 /tmp/run-sam
# Everything is drawn by the processor: these machines have no graphics card. The
# bus also starts programs of Plasma, which need to know where the screen will be.
session=(env HOME=/home/sam XDG_RUNTIME_DIR=/tmp/run-sam XDG_SESSION_TYPE=wayland WAYLAND_DISPLAY=wayland-0 XDG_CURRENT_DESKTOP=KDE KDE_FULL_SESSION=true KDE_SESSION_VERSION=6
    QT_QPA_PLATFORM=wayland KWIN_COMPOSE=Q QT_QUICK_BACKEND=software QT_FORCE_STDERR_LOGGING=1 LANG=C.UTF-8)
runuser -u sam -- "${session[@]}" dbus-run-session -- bash /tmp/session.sh &
as_sam() { runuser -u sam -- "${session[@]}" DBUS_SESSION_BUS_ADDRESS="$(cat /tmp/bus)" "$@"; }
until [[ -s /tmp/bus ]]; do sleep 0.5; done
script() { as_sam gdbus call --session --dest org.kde.plasmashell --object-path /PlasmaShell --method org.kde.PlasmaShell.evaluateScript "$1"; }
# The part of the file where Plasma keeps the panel and what is in it.
kept() { cat /home/sam/.config/plasma-org.kde.plasma.desktop-appletsrc; }

# Restarting the power service, as systemd would do it.
cat >/usr/local/bin/systemctl <<'POWER'
#!/bin/bash
[[ "$*" == "--user try-restart plasma-powerdevil.service" ]] || exit 1
echo restart >>/tmp/power.log
pkill -x dbus-test-tool; sleep 0.5
setsid dbus-test-tool black-hole --session --name=org.kde.Solid.PowerManagement >/dev/null 2>&1 &
sleep 0.5
POWER
chmod 755 /usr/local/bin/systemctl; : >/tmp/power.log; chmod 666 /tmp/power.log
setting() { as_sam nexora-settings "$@" 2>/dev/null; }
is() { [[ "$(setting get "$1")" == "$2" ]]; }
batteries() { kept | grep -c '^plugin=org.kde.plasma.battery$'; }

check 'starts with the NEXORA panel' 'until_true 60 "script \"print(panels().length)\" | grep -q 1"'
check 'the battery joins the tray' 'until_true 30 "is battery.percent false"'
check 'the first login shows its percentage' 'setting set --default battery.percent true && is battery.percent true && [[ -s /tmp/power.log ]]'
check 'the battery that comes back keeps it' 'sleep 3; is battery.percent true && until_true 40 "kept | grep -q ^showPercentage=true" && [[ "$(batteries)" == 1 ]]'
check 'hidden, then back to what NEXORA came with' 'setting set battery.percent false && sleep 2 && is battery.percent false && setting reset battery.percent && sleep 2 && is battery.percent true'
check 'another style keeps the percentage' 'setting set look.style mac && until_true 20 "is battery.percent true" && setting reset battery.percent && is battery.percent true && script "print(panels().length)" | grep 2'
check 'Plasma did not stop' 'pgrep -u sam -x plasmashell && ! grep "ended:" /tmp/plasma.log'
if (( failed )); then
    script "panels().forEach(function(p){ p.widgets().forEach(function(w){ print(w.id + ' ' + w.type + ' [' + w.configGroups + '] ; '); }); });"
    kept | grep -v '^$' | tail -n 80; tail -n 40 /tmp/plasma.log
fi
cp /tmp/plasma.log "$shots/"
exit $failed
