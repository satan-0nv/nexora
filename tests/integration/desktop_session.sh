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
check 'the wallpaper is applied' 'as_user xfconf-query -c xfce4-desktop -lv | grep nexora-green.jpg >/dev/null'
check 'the folders are green' '[[ "$(as_user xfconf-query -c xsettings -p /Net/IconThemeName)" == NEXORA-Dark ]]'
check 'the theme is applied' '[[ "$(as_user xfconf-query -c xsettings -p /Net/ThemeName)" == Orchis-Dark ]]'
check 'the dock is running' 'pgrep -u tester -f docklike >/dev/null || grep -q docklike /proc/"$(pgrep -u tester -x xfce4-panel | head -n1)"/maps'
if [[ "$edition" == lite ]]; then
    check 'the plugins are inside the taskbar, except the tray' '[[ "$(pgrep -u tester -fc panel/wrapper)" == 1 ]]'
    maps="$(cat /proc/"$(pgrep -u tester -x xfce4-panel | head -n1)"/maps)"
    for plugin in whiskermenu docklike pulseaudio-plugin notification-plugin xfce4powermanager; do
        check "taskbar plugin loaded: $plugin" 'grep -q "lib$plugin.so" <<<"$maps"'
    done
fi
used="$(memory)"
echo "MEMORY $edition: $used MB for the idle desktop (limit $max MB)"
# Own share of each program, in MB, biggest first.
for pid in $(pgrep -u tester); do
    awk -v name="$(cat /proc/$pid/comm 2>/dev/null)" '/^Pss:/ { printf "PSS %4d %s\n", $2 / 1024, name }' /proc/$pid/smaps_rollup 2>/dev/null || true
done | sort -rnk2 | head -n 22
check "the idle desktop stays under $max MB" '(( used <= max ))'

as_user xfce4-popup-whiskermenu || true
sleep 4; shot menu
as_user xdotool key Escape
as_user nexora-welcome >/dev/null 2>&1 &
sleep 4; shot welcome-again
check 'the taskbar can recognize the welcome screen' 'as_user xdotool search --onlyvisible --class "^nexora-welcome$" >/dev/null'

check 'the logo starts with its svg tag' '[[ "$(head -c 4 /usr/share/icons/hicolor/scalable/apps/nexora-logo.svg)" == "<svg" ]]'
# Drag the window to the left; the place it leaves must show the wallpaper again
# at once, while the button is still held.
check 'closing the lid puts the laptop to sleep' '[[ "$(as_user xfconf-query -c xfce4-power-manager -p /xfce4-power-manager/lid-action-on-battery)" == 1 ]]'
check 'battery saver on battery' '[[ "$(as_user xfconf-query -c xfce4-power-manager -p /xfce4-power-manager/profile-on-battery)" == power-saver ]]'
check 'the compositor is on' '[[ "$(as_user xfconf-query -c xfwm4 -p /general/use_compositing)" == true ]]'
X=0 Y=0 WIDTH=0 HEIGHT=0
eval "$(as_user xdotool search --onlyvisible --class '^nexora-welcome$' getwindowgeometry --shell | grep -E '^(X|Y|WIDTH|HEIGHT)=[0-9]+$')"
as_user xdotool mousemove "$((X + WIDTH / 2))" "$((Y - 15))" mousedown 1
for step in {1..18}; do as_user xdotool mousemove "$((X + WIDTH / 2 - step * 20))" "$((Y - 15))"; done
sleep 0.2; shot dragging
as_user xdotool mouseup 1
area="280x$HEIGHT+$((X + WIDTH - 290))+$Y"
different="$(compare -metric AE -fuzz 5% -extract "$area" "/shots/$edition-desktop.png" "/shots/$edition-dragging.png" null: 2>&1 | grep -oE '^[0-9.e+]+' || true)"
echo "DRAG $edition: window ${WIDTH}x$HEIGHT+$X+$Y, ${different:-unknown} different pixels in $area"
check 'a moved window leaves no trace' '(( WIDTH > 300 )) && [[ "${different:-none}" == 0 ]]'
pkill -u tester -x yad || true
as_user thunar >/dev/null 2>&1 &
as_user exo-open --launch TerminalEmulator >/dev/null 2>&1 &
sleep 7; shot windows
check 'the NEXORA terminal is the default one' 'pgrep -u tester -f "^nexora-terminal|/nexora-terminal" >/dev/null'
as_user nexora-vpn-center >/dev/null 2>&1 &
sleep 4; shot vpn
check 'the VPN window opens' 'as_user xdotool search --onlyvisible --class "nexora-vpn-center" >/dev/null'
pkill -u tester -f nexora-vpn-center || true
as_user nexora-security-center >/dev/null 2>&1 &
sleep 7; shot security
check 'the security window opens' 'as_user xdotool search --onlyvisible --class "nexora-security-center" >/dev/null'
pkill -u tester -f nexora-security-center || true
as_user nexora-antivirus-center >/dev/null 2>&1 &
sleep 5; shot antivirus
check 'the antivirus window opens' 'as_user xdotool search --onlyvisible --class "nexora-antivirus-center" >/dev/null'
pkill -u tester -f nexora-antivirus-center || true
windows=(backup snapshots); [[ "$edition" == full ]] || windows+=(bluetooth)
for name in "${windows[@]}"; do
    as_user "nexora-$name-center" >/dev/null 2>&1 &
    sleep 4; shot "$name"
    check "the window opens: $name" 'as_user xdotool search --onlyvisible --class "nexora-$name-center" >/dev/null'
    pkill -u tester -f "nexora-$name-center" || true
done
as_user nexora-customize >/dev/null 2>&1 &
sleep 4; shot customize
check 'the customization menu opens' 'running yad'
pkill -u tester -x yad || true

# The settings window, page by page, then every setting for real.
for page in system look bar windows apps; do
    as_user nexora-settings-center "$page" >>/tmp/settings-gui.log 2>&1 &
    sleep 4; shot "settings-$page"
done
check 'the settings window opens' 'as_user xdotool search --onlyvisible --class "nexora-settings-center" >/dev/null'
eval "$(as_user xdotool search --onlyvisible --class nexora-settings-center getwindowgeometry --shell | grep -E '^(X|Y)=[0-9]+$')"
as_user xdotool mousemove "$((X + 120))" "$((Y + 75))" click 1 type --delay 60 "ecran"
sleep 3; shot settings-search
check 'the settings window has no error' '! grep -iE "critical|assert|segfault" /tmp/settings-gui.log'
pkill -u tester -f nexora-settings-center || true
as_user bash /src/tests/integration/settings.sh || failed=1
place() { as_user nexora-settings set bar.place "$1"; sleep 2; as_user xdotool search --onlyvisible --class '^xfce4-panel$' getwindowgeometry --shell | grep -m1 '^Y='; }
check 'the taskbar really moves to the top, and back' '[[ "$(place top)" == "Y=0" && "$(place bottom)" != "Y=0" ]]'
for style in windows mac light nexora; do
    check "style: $style" 'as_user timeout 60 nexora-settings set look.style "$style"'
    sleep 6; shot "style-$style"
    check "style: $style keeps the taskbar" 'running xfce4-panel'
done
# With no pause: the taskbar is still starting when the next style arrives.
check 'styles one right after the other' 'for quick in mac windows light mac nexora; do as_user timeout 60 nexora-settings set look.style "$quick" || exit 1; done'
sleep 5
check 'the taskbar is there after that' 'running xfce4-panel'
check 'back to the NEXORA look' '[[ "$(as_user nexora-settings get look.dark) $(as_user nexora-settings get look.accent)" == "true #35a854" ]]'

# The login screen: root only, and every setting there reads back.
before="$(nexora-login list)"
for pair in color=#102030 theme=light place=left bar=bottom format=date photo=false size=15; do
    check "login screen: $pair" 'nexora-login set "${pair%%=*}" "${pair#*=}" && [[ "$(as_user nexora-login get "${pair%%=*}")" == "${pair#*=}" ]]'
done
check 'login screen: not without an administrator' '! as_user nexora-login set place right'
check 'login screen: bad values' '! nexora-login set place ../x && ! nexora-login set size 99 && ! nexora-login set nothing 1 && ! nexora-login picture </etc/passwd'
check 'login screen: reset' 'nexora-login reset all && [[ "$(nexora-login list)" == "$before" ]]'
as_user nexora-settings-center login >>/tmp/settings-gui.log 2>&1 &
sleep 5; shot settings-login; pkill -u tester -f nexora-settings-center || true

# Only a picture to look at: the login screen needs the display manager.
pkill -u tester -x thunar || true; pkill -u tester -f nexora-terminal || true
(DISPLAY=:9 timeout 8 lightdm-gtk-greeter --test-mode >/tmp/greeter.log 2>&1 || true) &
sleep 5; shot login; wait $! || true; head -c 400 /tmp/greeter.log

panel="$(pgrep -u tester -x xfce4-panel | head -n1)"
echo "--- session messages"; grep -iE 'critical|error|crash|segfault|restart' /tmp/session.log | sort | uniq -c | sort -rn | head -n 25 || true
sleep 10
check 'the panel did not restart' '[[ -n "$panel" && "$(pgrep -u tester -x xfce4-panel | head -n1)" == "$panel" ]]'
check 'no program crashed' '! grep -qiE "segmentation fault|core dumped" /tmp/session.log'
exit "$failed"
