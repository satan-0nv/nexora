# Uses the terminal like a person: a real window, a real keyboard and real shells.
# It is built with the memory checkers on, so a hidden mistake also fails here.
set -uo pipefail
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
shots="${1:-/tmp/shots}"; mkdir -p "$shots"
failed=0
check() { if (eval "$2") >/tmp/check.log 2>&1; then echo "ok   terminal: $1"; else echo "FAIL terminal: $1"; tail -n 6 /tmp/check.log | cut -c1-300; failed=1; fi; }
echo "::group::Packages"
sed -i '/^NoExtract/d' /etc/pacman.conf
pacman -Syu --noconfirm --needed base-devel meson gtk3 vte3 clang libbpf networkmanager xorg-server-xvfb xdotool xclip xfwm4 imagemagick adwaita-icon-theme ttf-jetbrains-mono ttf-dejavu inter-font desktop-file-utils >/dev/null || exit 1
useradd -m -s /bin/bash sam
cp -r "$src" /home/sam/src && chown -R sam: /home/sam/src "$shots"
runuser -u sam -- bash -c 'cd /home/sam/src && meson setup /home/sam/build apps --prefix=/usr -Dbuildtype=debug -Db_sanitize=address,undefined -Db_lundef=false && meson compile -C /home/sam/build && meson test -C /home/sam/build --print-errorlogs' || exit 1
meson install -C /home/sam/build --no-rebuild >/dev/null || exit 1
echo "::endgroup::"
check 'menu entries are valid' 'desktop-file-validate /usr/share/applications/org.nexora.*.desktop'
Xvfb :9 -screen 0 1200x760x24 >/dev/null 2>&1 & sleep 1.5
as() { runuser -u sam -- env DISPLAY=:9 HOME=/home/sam XDG_RUNTIME_DIR=/tmp/run LANG=C.UTF-8 SHELL=/bin/bash NO_AT_BRIDGE=1 GTK_THEME=Adwaita:dark ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1 "$@"; }
install -d -o sam -m 700 /tmp/run
as dbus-run-session xfwm4 >/dev/null 2>&1 & sleep 1.5
until_true() { local end=$((SECONDS + $1)); while (( SECONDS < end )); do eval "$2" && return; sleep 0.3; done; return 1; }
windows() { as xdotool search --onlyvisible --class nexora-terminal 2>/dev/null; }
shells() { pgrep -u sam -x bash -P "$(pgrep -u sam -x nexora-terminal | head -n1)" | wc -l; }
type() { as xdotool type --delay 25 "$1"; as xdotool key Return; sleep 0.6; }
press() { as xdotool key --clearmodifiers "$1"; sleep 0.8; }
out=/home/sam/out; as mkdir -p $out/dossier

as nexora-terminal -w $out -x sh -c 'pwd >'$out'/one; echo "$COLORTERM" >>'$out'/one'
check 'runs a command, in the folder asked, then closes' '[[ "$(cat $out/one)" == $'"'"'/home/sam/out\ntruecolor'"'"' ]]'
as nexora-terminal -e "touch $out/two"; check 'accepts one quoted command' '[[ -e $out/two ]]'
check 'unknown option' '! as nexora-terminal --nothing'
as nexora-terminal -w $out >term.log 2>&1 & 
check 'opens' 'until_true 20 "[[ -n \$(windows) ]] && (( \$(shells) == 1 ))"'
sleep 1.5; as xdotool windowfocus --sync "$(windows | tail -n1)"; sleep 0.5
type 'cd dossier'; type 'pwd >../three'
check 'the keyboard writes in the shell' '[[ "$(cat $out/three)" == $out/dossier ]]'
press ctrl+shift+t; type 'pwd >../four'
check 'new tab, same folder' '(( $(shells) == 2 )) && [[ "$(cat $out/four)" == $out/dossier ]]'
press ctrl+shift+d; type 'pwd >../five'; press ctrl+shift+e; type 'ls --color=always / | head -n 8'
check 'split twice, same folder' '(( $(shells) == 4 )) && [[ "$(cat $out/five)" == $out/dossier ]]'
type 'for i in 1 2 3 4 5 6; do printf "\033[3${i}m couleur $i \033[1m gras \033[0m\n"; done'
as import -window root "$shots/terminal-split.png"
type exit; check 'closing one part keeps the others' '(( $(shells) == 3 ))'
press ctrl+shift+w; check 'close with the keyboard' '(( $(shells) == 2 ))'
printf 'echo un >%s/six\necho deux >>%s/six\n' $out $out | as xclip -selection clipboard -i
press ctrl+shift+v; as import -window root "$shots/terminal-paste.png"
check 'several lines: asks before pasting' '[[ ! -e $out/six ]] && (( $(windows | wc -l) >= 1 ))'
press Escape; sleep 0.5; check 'refused: nothing is pasted' '[[ ! -e $out/six ]]'
printf 'touch %s/seven' $out | as xclip -selection clipboard -i
press ctrl+shift+v; press Return; check 'one line: pasted directly, not run' 'until_true 5 "[[ -e $out/seven ]]"'
type 'echo aiguille'; press ctrl+shift+f; as xdotool type aiguille; sleep 0.8; as import -window root "$shots/terminal-search.png"; press Escape
press ctrl+plus; press ctrl+0; press F11; press F11
type 'sleep 60'; press ctrl+shift+w; sleep 0.5
check 'a running program: asks before closing' 'pgrep -u sam -x sleep'
press Escape; press ctrl+c; type 'exit'; sleep 0.5; type 'exit'
check 'the last shell closes the window' 'until_true 8 "[[ -z \$(pgrep -u sam -x nexora-terminal) ]]"'
check 'no memory error' '! grep -E "AddressSanitizer|runtime error|CRITICAL|Segmentation" term.log'
head -n 20 term.log
for theme in nuit braise clair; do
    as nexora-terminal --theme $theme -T "$theme" >/dev/null 2>&1 & sleep 3
    as xdotool windowfocus "$(windows | tail -n1)"; type 'ls --color=always -l / | head -n 12'; as import -window root "$shots/terminal-$theme.png"
    pkill -u sam -x nexora-terminal; sleep 0.5
done
exit $failed
