# The larger window of the antivirus, on a virtual screen, with the real programs
# behind it: it opens, scans, puts a file aside and gives way when asked.
set -uo pipefail
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
shots="${1:-/tmp/shots}"; mkdir -p "$shots"
failed=0
check() { if (eval "$2") >/tmp/check.log 2>&1; then echo "ok   window: $1"; else echo "FAIL window: $1"; tail -n 14 /tmp/check.log | cut -c1-400; failed=1; fi; }

echo "::group::Packages"
sed -i '/^NoExtract/d' /etc/pacman.conf
pacman -Syu --noconfirm --needed base-devel meson gtk3 vte3 clang libbpf rust webkit2gtk-4.1 networkmanager polkit curl clamav python xorg-server-xvfb xorg-xprop xorg-xwininfo xorg-xrandr xfwm4 xdotool imagemagick python-pillow adwaita-icon-theme \
    inter-font ttf-jetbrains-mono tesseract tesseract-data-fra >/dev/null || exit 1
useradd -m sam
cp -r "$src" /home/sam/src && chown -R sam: /home/sam/src
begin=$SECONDS
runuser -u sam -- bash -c 'cd /home/sam/src/packaging/apps && PKGDEST=/tmp makepkg --force --nodeps' || exit 1
runuser -u sam -- bash -c 'cd /home/sam/src/packaging/antivirus-app && PKGDEST=/tmp makepkg --force --nodeps' >/tmp/build.log 2>&1 || { tail -n 60 /tmp/build.log; exit 1; }
echo "     built in $((SECONDS - begin)) s"; grep "^test result" /tmp/build.log
pacman -Udd --noconfirm /tmp/nexora-apps-*.pkg.tar.zst /tmp/nexora-antivirus-app-*.pkg.tar.zst >/dev/null || exit 1
rm -rf /home/sam/src
echo "::endgroup::"
echo "     $(du -h /tmp/nexora-antivirus-app-*.pkg.tar.zst | cut -f1) for the package"

mkdir -p /run/sam && chown sam: /run/sam && chmod 700 /run/sam
down=/home/sam/Downloads
sam() { runuser -u sam -- env HOME=/home/sam XDG_RUNTIME_DIR=/run/sam LANG=fr_FR.UTF-8 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/sam/bus DISPLAY=:9 NO_AT_BRIDGE=1 GTK_THEME="${THEME:-Adwaita:dark}" LIBGL_ALWAYS_SOFTWARE=1 "$@"; }
sam mkdir -p "$down"
echo "Nexora.Test:0:*:$(printf 'NEXORA-HARMLESS-TEST-FILE' | od -An -tx1 | tr -d ' \n')" >/var/lib/clamav/test.ndb
printf 'NEXORA-HARMLESS-TEST-FILE' | sam tee "$down/facture <img src=x onerror=alert(1)>.exe" >/dev/null
# Answers in the place of the service, which needs a real kernel of its own.
mv /usr/bin/nexora-shield /usr/bin/nexora-shield.real
cat >/usr/bin/nexora-shield <<'SH'
#!/bin/bash
echo "$*" >>/tmp/shield-orders
case "$1" in
    status) printf 'on=1\npaused=1\nforbidden=0\nseen=9\nlost=0\n' ;;
    list) state=paused; ! grep -q '^stop 7$' /tmp/shield-orders || state=stopped
        printf '7\t%s\t%s\transom\t/home/sam/Downloads/facture.py\tUn programme abîme tes fichiers\t« facture.py » a rendu 9 documents illisibles en quelques secondes, comme un rançongiciel.\n' "$(date +%s)" $state ;;
esac
SH
chmod 755 /usr/bin/nexora-shield; touch /tmp/shield-orders; chmod 666 /tmp/shield-orders

# The settings of NEXORA: it puts new windows in the middle.
sam mkdir -p /home/sam/.config/xfce4/xfconf/xfce-perchannel-xml
install -o sam -m644 "$src/profile/layers/xfce-modern/airootfs/etc/skel/.config/xfce4/xfconf/xfce-perchannel-xml/xfwm4.xml" /home/sam/.config/xfce4/xfconf/xfce-perchannel-xml/
Xvfb :9 -noreset -screen 0 1366x768x24 >/dev/null 2>&1 & sleep 1
# Whatever its size, this screen says that it is a 1280 x 1024 one.
DISPLAY=:9 xrandr --setmonitor laptop 1366/344x768/194+0+0 screen || exit 1
sam dbus-daemon --session --address=unix:path=/run/sam/bus --nofork --nopidfile >/dev/null 2>&1 & sleep 1
sam xfwm4 >/dev/null 2>&1 & sleep 1
picture() { import -display :9 -window root "$shots/$1.png"; }
# What a person can read on the screen, and where.
text() { picture "$1"; magick "$shots/$1.png" -colorspace gray -negate -resize 250% /tmp/ocr.png; tesseract /tmp/ocr.png - -l fra --psm 11 2>/dev/null | tr -s '\n'; }
read_for() { for _ in $(seq 20); do text "$1" >/tmp/text.txt; ! grep -qi -- "$2" /tmp/text.txt || return 0; sleep 1; done; cat /tmp/text.txt; return 1; }
# The lowest orange button: the main action of the page.
press() { python - "$shots/$1.png" >/tmp/place <<'PY' || return 1
import sys
from PIL import Image
image = Image.open(sys.argv[1]).convert("RGB")
wide, high = image.size
pixels = image.load()
orange = [(x, y) for y in range(high) for x in range(wide) if all(abs(a - b) < 6 for a, b in zip(pixels[x, y], (255, 148, 112)))]
if len(orange) < 500: sys.exit("no button")
bottom = max(y for _, y in orange)
button = [(x, y) for x, y in orange if y > bottom - 36]
print(sum(x for x, _ in button) // len(button), sum(y for _, y in button) // len(button))
PY
    DISPLAY=:9 xdotool mousemove $(cat /tmp/place) sleep 0.2 click 1; }

sam nexora-antivirus-center >/tmp/gui.log 2>&1 &
check 'the usual command opens the larger window' 'for _ in $(seq 40); do DISPLAY=:9 xdotool search --onlyvisible --name "NEXORA Antivirus" && pgrep -x nexora-antiviru && exit 0; sleep 0.5; done; cat /tmp/gui.log; false'
check 'the bar shows the icon of NEXORA' 'DISPLAY=:9 xprop -id "$(DISPLAY=:9 xdotool search --onlyvisible --name "NEXORA Antivirus" | tail -n 1)" WM_CLASS | grep -i nexora-antivirus-center'
cat >/tmp/place.py <<'PY'
import re, subprocess, sys
window = subprocess.run(["xdotool", "search", "--onlyvisible", "--name", "NEXORA Antivirus"], capture_output=True, text=True).stdout.split()[-1]
about = subprocess.run(["xwininfo", "-id", window], capture_output=True, text=True).stdout
x, y, wide, high = (int(re.search(name + r":\s+(-?\d+)", about)[1]) for name in ("Absolute upper-left X", "Absolute upper-left Y", "Width", "Height"))
print(x, y, wide, high)
sys.exit(not (x >= 0 and y >= 0 and wide >= 720 and x + wide <= 1366 and y + high <= 740))
PY
check 'the whole window is on the screen of a small laptop' 'sleep 1; DISPLAY=:9 python /tmp/place.py'
check 'a program on pause is shown first' 'read_for 1-paused "comme un rançongiciel"'
check 'the person ends it' 'press 1-paused && read_for 2-stopped "Programme arrêté" && grep -x "stop 7" /tmp/shield-orders'
sam nexora-antivirus-center "$down/"* >>/tmp/gui.log 2>&1
check 'a file from the file manager: the same window reads it' 'read_for 3-found "fichier suspect" && [[ "$(DISPLAY=:9 xdotool search --onlyvisible --name "NEXORA Antivirus" | wc -l)" -le 2 && "$(pgrep -xc nexora-antiviru)" == 1 ]]'
check 'a name made to deceive stays a name' 'grep -F "onerror" /tmp/text.txt || { text 3-found | tee /dev/stderr | grep -F "onerror"; }'
check 'quarantine' 'press 3-found && read_for 4-kept "est en quarantaine" && ! ls "$down" | grep facture'
check 'nothing is asked to the Internet' '! grep -iE "http|violat|refused to|panick" /tmp/gui.log'
check 'closing it ends everything' 'DISPLAY=:9 xdotool search --onlyvisible --name "NEXORA Antivirus" windowclose; for _ in $(seq 20); do pgrep -x nexora-antiviru || exit 0; sleep 0.5; done; ps aux | grep nexora; false'
main=$(sam nexora-antivirus-center >/dev/null 2>&1 & sleep 6; pgrep -x nexora-antiviru)
echo "     memory: $(for p in $main $(pgrep -f WebKit); do awk '/^Pss:/ { print $2 }' "/proc/$p/smaps_rollup"; done | awk '{ n += $1 } END { print int(n / 1024) }') MB with its web engine"
pkill -x nexora-antiviru; sleep 1
sam env NEXORA_LIGHT_WINDOW=1 nexora-antivirus-center >/tmp/light.log 2>&1 & sleep 5
check 'the light window of Lite: the shield is there too' 'picture 5-light; DISPLAY=:9 xdotool search --onlyvisible --class nexora-antivirus-center && ! grep -i critical /tmp/light.log'
echo "     memory: $(awk '/^Pss:/ { print int($2 / 1024) }' "/proc/$(pgrep -f '^nexora-antivirus-center' | tail -n 1)/smaps_rollup") MB for the light one"
exit $failed
