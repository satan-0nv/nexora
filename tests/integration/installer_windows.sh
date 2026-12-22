#!/usr/bin/env bash
# Opens the real windows of nexora-install on a virtual screen, answers with the
# keyboard and the mouse, and takes a screenshot of each one. The disk is never
# touched: install-disk is replaced.
#   installer_windows.sh SCREENSHOTS      root, disposable Arch container
set -euo pipefail
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
shots="$1"; mkdir -p "$shots"
src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
failed=0
check() { if eval "$2"; then printf 'ok   %s\n' "$1"; else printf 'FAIL %s\n' "$1" >&2; failed=1; fi; }
pacman -Syu --noconfirm --needed yad xorg-server-xvfb xorg-setxkbmap xorg-xkbcomp xdotool xorg-xwininfo xfwm4 dbus imagemagick adwaita-icon-theme ttf-dejavu tzdata >/dev/null

work="$(mktemp -d)"; mkdir -p "$work"/{lib,live,stubs,home}
export WORK="$work" NEXORA_TEST=1 NEXORA_LIB="$work/lib" NEXORA_LIVE_MARKER="$work/live" NEXORA_EDITION_CONF="$work/edition.conf" \
    NEXORA_ETC=/etc HOME="$work/home" LC_ALL=C.UTF-8 DISPLAY=:7 XDG_SESSION_TYPE=x11
echo EDITION=lite >"$NEXORA_EDITION_CONF"
stub() { printf '#!/usr/bin/env bash\n%s\n' "$2" >"$work/stubs/$1"; chmod +x "$work/stubs/$1"; }
stub nexora-language "exec bash '$src/profile/airootfs/usr/local/bin/nexora-language' \"\$@\""
stub localectl ':'
stub sudo 'exec "$@"'
stub systemctl ':'
stub curl ':'
stub timedatectl 'cd /usr/share/zoneinfo && find Africa America Asia Europe -type f | sort'
stub nexora-laptop 'echo laptop-battery'
stub nexora-drivers 'echo none'
cat >"$NEXORA_LIB/install-disk" <<'D'
#!/usr/bin/env bash
case "$1" in
    --list) printf '/dev/sda\t476,9G\tSamsung SSD & Co\tvfat, ntfs\tid-a\n/dev/sdb\t1,8T\tWDC <Disk>\text4\tid-b\n' ;;
    --check) ;;
    --reserved) exit 1 ;;
    *) cp -- "$1" "$WORK/config"; cat >"$WORK/secrets"
       for n in 10 40 70; do echo "@@ $n Étape $n"; echo "paquet <a@b.c> & suite $n"; sleep 4; done; echo '@@ 100 Fin' ;;
esac
D
chmod +x "$NEXORA_LIB/install-disk"
export PATH="$work/stubs:$PATH"

Xvfb :7 -screen 0 1280x1024x24 >/dev/null 2>&1 &
sleep 2; dbus-run-session xfwm4 --compositor=off >/dev/null 2>&1 &
sleep 1
bash "$src/profile/airootfs/usr/local/bin/nexora-install" </dev/null >"$work/out" 2>&1 &
installer=$!

last='' window='' number=0
# geometry ID: sets X, Y, WIDTH and HEIGHT, without the window borders.
geometry() {
    local text; text="$(xwininfo -id "$1")"
    X="$(sed -n 's/.*Absolute upper-left X: *//p' <<<"$text")" Y="$(sed -n 's/.*Absolute upper-left Y: *//p' <<<"$text")"
    WIDTH="$(sed -n 's/^ *Width: *//p' <<<"$text")" HEIGHT="$(sed -n 's/^ *Height: *//p' <<<"$text")"
}
# Waits for a window that was not there before, then shows it.
next() {
    local id='' seen=''
    for _ in {1..60}; do
        id="$(xdotool search --onlyvisible --class nexora-install 2>/dev/null | tail -n1 || true)"
        # A new window can get the number of the previous one.
        seen="$id:$([[ -z "$id" ]] || xdotool getwindowpid "$id" 2>/dev/null || true)"
        # The window that is closing can still be listed: it must stay open.
        if [[ -n "$id" && "$seen" != "$last" ]] && sleep 0.7 && xwininfo -id "$id" >/dev/null 2>&1; then break; fi
        id=''; sleep 0.25
    done
    number=$((number + 1))
    [[ -n "$id" ]] || { echo "FAIL no window for step $number: $1" >&2; import -window root "$shots/$number-missing.png"; cat "$work/out" >&2; exit 1; }
    last="$seen" window="$id"; xdotool windowactivate --sync "$id"; sleep 0.3
    local X Y WIDTH HEIGHT
    geometry "$id"
    check "windows: $1 fits on a small screen" "(( $Y >= 0 && $HEIGHT <= 660 && $WIDTH <= 1024 ))"
    import -window root "$shots/$(printf '%02d' "$number")-$1.png"
}
key() { xdotool key --clearmodifiers "$@"; sleep 0.3; }
write() { xdotool type --clearmodifiers --delay 40 "$1"; sleep 0.3; }
proceed() {
    local X Y WIDTH HEIGHT
    geometry "$window"
    xdotool mousemove "$((X + WIDTH - 80))" "$((Y + HEIGHT - 50))" click 1
    sleep 0.3
}
next language; proceed
next keyboard; proceed
next keyboard-test
check 'windows: AZERTY is really active' 'setxkbmap -query | grep -qE "layout: +fr$"'
key --delay 80 24 25 26; import -window root "$shots/03-typed.png"; proceed
next hostname; proceed
next account; write sam; proceed
next password; write 'secret1'; key Tab; write 'secret1'; import -window root "$shots/06-typed.png"; proceed
next timezone; write Casablanca; sleep 1; import -window root "$shots/07-search.png"; key Escape; proceed
next disk; proceed
next disk-notice; key Return
next disk-again; key Down; proceed
next method; key Down; proceed
next summary; key space; import -window root "$shots/12-checked.png"; proceed
next progress; sleep 5; import -window root "$shots/13-progress.png"
xdotool key Escape; next progress-again
for _ in {1..60}; do grep -q "@@ 100" "$work"/../tmp.*/log 2>/dev/null && break; sleep 0.5; done
next finished; key Escape
wait "$installer" || true
echo "--- configuration"; cat "$work/config" || true
check 'windows: the answers reach the installation' 'for line in LANGUAGE=fr KEYBOARD=fr HOSTNAME=nexora USERNAME=sam TIMEZONE=Africa/Casablanca ENCRYPT=0 EDITION=lite; do grep -Fxq "$line" "$work/config" || return 1; done'
check 'windows: a disk has to be chosen' 'grep -Fxq DISK=/dev/sda "$work/config"'
check 'windows: the password is right' '[[ "$(head -n1 "$work/secrets")" == secret1 ]]'
check 'windows: no warning from yad' '! grep -iE "unknown option|markup|unable to parse" "$work/out"'
cut -c1-200 "$work/out" | tail -n 20
exit "$failed"
