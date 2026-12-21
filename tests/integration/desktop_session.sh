#!/usr/bin/env bash
# Opens the real XFCE desktop of an installed NEXORA (the target made by
# install_target.sh, imported as a container) on a virtual screen, measures
# its memory and takes screenshots into /shots.
#   desktop_session.sh EDITION MAX_MB
set -euo pipefail

edition="$1" max="$2"
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
failed=0
check() { if eval "$2"; then printf 'ok   %s\n' "$1"; else printf 'FAIL %s\n' "$1" >&2; failed=1; fi; }

# The mirror list and package databases are those of the installation.
echo 'nameserver 1.1.1.1' >/etc/resolv.conf 2>/dev/null || true
pacman -S --noconfirm --needed xorg-server-xvfb imagemagick xdotool >/dev/null
mkdir -p /run/dbus /shots
dbus-daemon --system --fork
install -d -m 700 -o tester -g tester /run/user/1000
Xvfb :9 -screen 0 1280x1024x24 -nolisten tcp >/dev/null 2>&1 &
sleep 2
as_user() { runuser -u tester -- env HOME=/home/tester DISPLAY=:9 XDG_RUNTIME_DIR=/run/user/1000 XDG_SESSION_TYPE=x11 \
    XDG_CURRENT_DESKTOP=XFCE DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus "$@"; }
shot() { import -display :9 -window root "/shots/$edition-$1.png"; }
# Proportional memory of everything the user runs, in MB. The virtual screen
# belongs to root and is not counted.
memory() { cat $(pgrep -u tester | sed 's|.*|/proc/&/smaps_rollup|') 2>/dev/null | awk '/^Pss:/ { s += $2 } END { print int(s / 1024) }'; }
running() { pgrep -u tester -x "$1" >/dev/null; }

as_user dbus-daemon --session --address=unix:path=/run/user/1000/bus --fork
as_user xfce4-session >/tmp/session.log 2>&1 &
sleep 20
check 'the welcome screen opens' 'running yad'
running yad || { as_user timeout 5 nexora-welcome || true; }
as_user xrandr | head -n 5
shot welcome
pkill -u tester -x yad || true
sleep 8
shot desktop
for program in xfce4-session xfwm4 xfce4-panel xfdesktop xfsettingsd; do
    check "$program is running" 'running "$program"'
done
check 'the wallpaper is applied' 'as_user xfconf-query -c xfce4-desktop -lv | grep nexora-waves.jpg >/dev/null'
check 'the theme is applied' '[[ "$(as_user xfconf-query -c xsettings -p /Net/ThemeName)" == Orchis-Dark ]]'
check 'the dock is running' 'pgrep -u tester -f docklike >/dev/null || grep -q docklike /proc/"$(pgrep -u tester -x xfce4-panel | head -n1)"/maps'
used="$(memory)"
echo "MEMORY $edition: $used MB for the idle desktop (limit $max MB)"
ps -u tester -o rss=,comm= --sort=-rss | head -n 20
check "the idle desktop stays under $max MB" '(( used <= max ))'

as_user xfce4-popup-whiskermenu || true
sleep 4; shot menu
as_user xdotool key Escape
as_user nexora-welcome >/dev/null 2>&1 &
sleep 4; shot welcome-again
pkill -u tester -x yad || true
as_user thunar >/dev/null 2>&1 &
as_user xfce4-terminal >/dev/null 2>&1 &
sleep 7; shot windows
as_user nexora-customize >/dev/null 2>&1 &
sleep 4; shot customize
check 'the customization menu opens' 'running yad'
pkill -u tester -x yad || true

panel="$(pgrep -u tester -x xfce4-panel | head -n1)"
echo "--- session messages"; grep -iE 'critical|error|crash|segfault|restart' /tmp/session.log | sort | uniq -c | sort -rn | head -n 25 || true
sleep 10
check 'the panel did not restart' '[[ -n "$panel" && "$(pgrep -u tester -x xfce4-panel | head -n1)" == "$panel" ]]'
check 'no program crashed' '! grep -qiE "segmentation fault|core dumped" /tmp/session.log'
exit "$failed"
