#!/usr/bin/env bash
# Goes through the screens of nexora-install with prepared answers. Nothing is
# installed: install-disk is replaced by a program that records what it gets.
set -euo pipefail

bin="$(cd -- "$1" && pwd)"
work="$(mktemp -d)"
trap 'rm -rf -- "${work:?}"' EXIT
failed=0
check() { if eval "$2"; then printf 'ok   %s\n' "$1"; else printf 'FAIL %s\n' "$1" >&2; failed=1; fi; }

export LOG="$work/log" WORK="$work" NEXORA_TEST=1 NEXORA_LIB="$work/lib" NEXORA_LIVE_MARKER="$work/live" \
    NEXORA_EDITION_CONF="$work/edition.conf" NEXORA_ETC="$work/etc" DISPLAY=:9 XDG_SESSION_TYPE=x11 HOME="$work/home"
unset WAYLAND_DISPLAY
mkdir -p "$work"/{lib,live,etc,home,stubs}
echo EDITION=lite >"$NEXORA_EDITION_CONF"
stub() { printf '#!/usr/bin/env bash\n%s\n' "$2" >"$work/stubs/$1"; chmod +x "$work/stubs/$1"; }
stub nexora-language "exec bash '$bin/nexora-language' \"\$@\""
stub localectl 'echo "localectl $*" >>"$LOG"'
stub setxkbmap 'echo "setxkbmap $*" >>"$LOG"'
stub sudo 'exec "$@"'
stub systemctl 'echo "systemctl $*" >>"$LOG"'
stub sleep ':'
stub flock '[[ ! -e "$WORK/busy" ]]'
stub timedatectl 'printf "%s\n" Africa/Casablanca Europe/Paris UTC'
stub nexora-laptop 'echo "${STUB_KIND:-desktop}"'
stub nexora-drivers 'echo "${STUB_CARD:-none}"'
stub curl '[[ ! -e "$WORK/offline" ]]'
# One line of "answers" per window: exit code, a space, then the output.
stub yad 'for argument; do [[ "$argument" != --progress ]] || { cat >>"$RUN/progress"; exit 0; }; done
printf "%s\n" "$*" >>"$RUN/windows"
n=$(( $(cat "$RUN/n") + 1 )); echo "$n" >"$RUN/n"
line="$(sed -n "${n}p" "$RUN/answers")"
[[ -n "$line" ]] || { echo "no answer left for window $n: $*" >>"$RUN/unexpected"; exit 70; }
[[ "$line" != *CONNECT* ]] || rm -f -- "${WORK:?}/offline"
printf "%b" "${line#* }"; exit "${line%% *}"'
cat >"$NEXORA_LIB/install-disk" <<'D'
#!/usr/bin/env bash
case "$1" in
    --list) printf '/dev/sda\t100G\tVieux & <Disque>\tntfs, ext4\tid-a\n/dev/nvme0n1\t500G\tSSD\tvide\tid-n\n' ;;
    --check) exit 0 ;;
    --reserved) [[ "$2" == games ]]; exit ;;
    --close) echo "install-disk --close" >>"$LOG" ;;
    *) echo "install-disk $*" >>"$LOG"; cp -- "${@: -1}" "$RUN/config"; cat >"$RUN/secrets"
       echo '@@ 50 Au milieu'; echo 'une <ligne> & \n'; echo '!! Remarque importante'
       if [[ "$1" != --desktop ]]; then exit "${STUB_RESULT:-0}"; fi ;;
esac
D
chmod +x "$NEXORA_LIB/install-disk"
export PATH="$work/stubs:$PATH"

# go ANSWER...: runs the installer in a new directory; its exit code goes to
# "code". Unexpected windows are printed.
export RUN
run=0
go() {
    run=$((run + 1)); RUN="$work/run-$run"; mkdir -p "$RUN"
    printf '%s\n' "$@" >"$RUN/answers"; echo 0 >"$RUN/n"; : >"$RUN/windows"; : >"$LOG"
    code=0; timeout 60 bash "$bin/nexora-install" >"$RUN/out" 2>&1 || code=$?
    if [[ -e "$RUN/unexpected" ]]; then cut -c1-300 "$RUN/unexpected"; fi
}
has() { grep -Fxq -- "$1" "$RUN/config"; }
count() { grep -c -- "$1" "$RUN/windows" || true; }

plain=('0 fr' '0 fr' '0 azq' '0 mon-pc' '0 sam' '0 secret|1\nsecret|1\n' '0 ' '0 /dev/sda' '0 0' '0 TRUE' '1 ')
go "${plain[@]}"
check 'assistant: a simple installation' '(( code == 0 )) && grep -q "^install-disk " "$LOG"'
check 'assistant: every answer reaches the installation' 'has DISK=/dev/sda && has DISK_ID=id-a && has ENCRYPT=0 && has HOSTNAME=mon-pc && has USERNAME=sam && has LANGUAGE=fr && has KEYBOARD=fr && has TIMEZONE=Europe/Paris && has EDITION=lite'
check 'assistant: AZERTY is active before the passwords' 'grep -q "setxkbmap .*-layout fr" "$LOG" && grep -q "set-keymap fr-latin1" "$LOG" && [[ "$(grep -n "Quel clavier" "$RUN/windows" | head -n1 | cut -d: -f1)" -lt "$(grep -n "Mot de passe de" "$RUN/windows" | head -n1 | cut -d: -f1)" ]]'
check 'assistant: the password is passed as typed' '[[ "$(sed -n 1p "$RUN/secrets")" == "secret|1" ]]'
check 'assistant: no password in the configuration, the commands or the logs' '! grep -q "secret|1" "$RUN/config" "$LOG" "$RUN/windows" "$RUN/out"'
check 'assistant: the disk is named in the confirmation' 'grep -q "Effacer tout le contenu de /dev/sda" "$RUN/windows"'
check 'assistant: names of disks cannot break the window' 'grep -q "Vieux &amp; &lt;Disque&gt;" "$RUN/windows"'
check 'assistant: progress is shown' 'grep -qx 50 "$RUN/progress" && grep -qx "#Au milieu" "$RUN/progress" && grep -Fqx "#une &lt;ligne&gt; &amp; /n" "$RUN/progress"'
check 'assistant: remarks are shown at the end' '[[ "$(count "^Remarque importante")" == 1 ]]'

go '0 fr' '0 ' '0 ' '0 pc' '0 sam' '0 secret1\nsecret1\n' '0 ' '0 /dev/sda' '0 0' '0 FALSE' '0 ' '0 TRUE' '1 '
check 'assistant: Enter keeps AZERTY after choosing French' 'has KEYBOARD=fr'
check 'assistant: nothing starts without the confirmation' '[[ "$(count "Effacer tout le contenu")" == 2 ]]'

go '0 de' '0 fr' '0 ' '0 pc' '0 sam' '0 secret1\nsecret1\n' '0 Africa/Casablanca' '0 /dev/nvme0n1' '0 1' '0 pass word1\npass word1\n' '0 TRUE' '1 '
check 'assistant: language and keyboard can differ' 'has LANGUAGE=de && has KEYBOARD=fr && has TIMEZONE=Africa/Casablanca'
check 'assistant: encryption' 'has ENCRYPT=1 && has DISK=/dev/nvme0n1 && [[ "$(sed -n 2p "$RUN/secrets")" == "pass word1" ]]'

go '0 fr' '0 fr' '0 ' '0 bad name' '0 ' '0 pc' '0 Sam' '0 ' '0 games' '0 ' '0 sam' '0 secret1\n\n' '0 ' '0 secret1\nsecret2\n' '0 ' '0 abc\nabc\n' '0 ' '0 secret1\nsecret1\n' '0 ' '0 /dev/sda' '0 1' '0 motdepassé\nmotdepassé\n' '0 ' '0 motdepasse\nmotdepasse\n' '0 TRUE' '1 '
check 'assistant: wrong names and passwords are asked again' '(( code == 0 )) && has HOSTNAME=pc && has USERNAME=sam && [[ "$(sed -n 1p "$RUN/secrets")" == secret1 && "$(sed -n 2p "$RUN/secrets")" == motdepasse ]]'

go '0 fr' '0 fr' '0 ' '2 ' '252 ' '0 '
check 'assistant: Back returns to the keyboard' '(( code == 0 )) && [[ "$(count "Quel clavier")" == 2 && ! -e "$RUN/config" ]]'
go '0 fr' '0 fr' '0 ' '0 pc' '0 sam' '2 ' '0 tom' '0 secret1\nsecret1\n' '0 ' '0 none' '0 ' '0 /dev/sda' '2 ' '252 ' '0 '
check 'assistant: Back from a password returns to the name' '(( code == 0 )) && [[ "$(count "Ton compte pourra")" == 2 && "$(count "Sur quel disque")" == 3 ]]'
go '252 ' '0 '
check 'assistant: closing the window quits without touching the disk' '(( code == 0 )) && [[ ! -e "$RUN/config" ]]'
go '252 ' '1 ' '0 fr' '252 ' '0 '
check 'assistant: closing by mistake can be cancelled' '(( code == 0 )) && [[ "$(count "Which language")" == 2 ]]'

touch "$work/offline"
go '0 fr' '0 fr' '0 ' '0 ' '0 CONNECT' "${plain[@]:3}"
check 'assistant: waits for the network' '(( code == 0 )) && [[ "$(count "Pas de connexion")" == 2 && -e "$RUN/config" ]]'

export STUB_RESULT=3
go "${plain[@]:0:10}" '0 ' '1 '
check 'assistant: a network failure can be continued' '(( code == 0 )) && grep -q "^install-disk --desktop" "$LOG"'
go "${plain[@]:0:10}" '1 ' '0 '
check 'assistant: giving up closes the disk' '(( code == 1 )) && grep -qx "install-disk --close" "$LOG"'
export STUB_RESULT=1
go "${plain[@]:0:10}" '0 '
check 'assistant: a failure is not announced as a success' '(( code == 1 )) && [[ "$(count "NEXORA est installé")" == 0 && -s "$HOME/nexora-install.log" ]]'
unset STUB_RESULT
touch "$work/busy"; go '0 '; rm -f -- "${work:?}/busy"
check 'assistant: only one at a time' '(( code == 0 )) && [[ "$(count "déjà ouvert")" == 1 && ! -e "$RUN/config" ]]'
export STUB_KIND=laptop-battery
go "${plain[@]}"
check 'assistant: a laptop on battery is asked for its charger' '[[ "$(count "Branche le chargeur")" == 1 ]]'
export NEXORA_LIVE_MARKER="$work/nothing"
go "${plain[@]}"
check 'assistant: refused outside the live image' '(( code == 1 )) && [[ ! -e "$RUN/config" ]]'
exit "$failed"
