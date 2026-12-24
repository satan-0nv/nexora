# The night mode of the XFCE editions, on a virtual screen, with the real program
# that keeps the settings of XFCE. The colours are read back from the screen.
shots="${1:-/tmp/shots}"
source "$(dirname -- "${BASH_SOURCE[0]}")/prepare.sh"
prepare night xfconf xorg-xrandr
session

# "100 86 71": how much red, green and blue is left.
colours() { sam nexora-night status | sed -n 's/^écran 1 *rouge \([0-9]*\) % *vert \([0-9]*\) % *bleu \([0-9]*\) %.*/\1 \2 \3/p'; }
put() { sam nexora-settings set "$1" "$2"; }
runs() { pgrep -u sam -x nexora-night | wc -l; }
plain='[[ "$(colours)" == "100 100 100" ]]'
warm='read -r r g b < <(colours) && (( r == 100 && g < 95 && b < g ))'

check 'the entry of the session is valid' 'desktop-file-validate /etc/xdg/autostart/org.nexora.night.desktop'
# A new virtual screen has no colours at all until somebody writes them: what counts
# is that they are the same after.
check 'off at first: the screen is left alone, and nothing keeps running' 'before="$(colours)"; sam timeout 5 nexora-night; code=$?; echo "code $code, $(runs) running, colours $before then $(colours)"; [[ "$code $(runs) $(colours)" == "0 0 $before" ]]'
check 'the settings have it' 'sam nexora-settings list | grep -i "mode nuit"'
put display.night-from 0; put display.night-to 0
check 'on, all day: warmer, with less blue' 'put display.night true; until_true 8 "$warm" && colours'
sleep 2; echo "COLOURS 4500 K: $(colours)"
check 'the usual colours of 4500 K' 'read -r r g b < <(colours); (( g >= 84 && g <= 90 && b >= 68 && b <= 78 ))'
check 'only one at a time' 'sam timeout 5 nexora-night; [[ "$(runs)" == 1 ]]'
check 'the slider changes the screen at once' 'put display.night-warmth 2500; until_true 6 "read -r r g b < <(colours); (( b < 50 ))"'
check 'the settings read it back' '[[ "$(sam nexora-settings get display.night) $(sam nexora-settings get display.night-warmth)" == "true 2500" ]]'
sam xrandr --output screen --gamma 1:1:1; sam xrandr --setmonitor other auto screen; sam xrandr --output screen --primary
check 'the colours come back after a change of screen' 'until_true 6 "$warm"'
hour=$((10#$(sam date +%H)))
check 'outside its hours: normal' 'put display.night-from $(( (hour + 2) % 24 )); put display.night-to $(( (hour + 3) % 24 )); until_true 8 "$plain" && [[ "$(runs)" == 1 ]]'
check 'inside its hours: warm' 'put display.night-from $(( (hour + 23) % 24 )); put display.night-to $(( (hour + 3) % 24 )); until_true 8 "$warm"'
check 'at rest it does nothing' 'pid=$(pgrep -u sam -x nexora-night); a=$(awk "{print \$14 + \$15}" /proc/$pid/stat); sleep 12; b=$(awk "{print \$14 + \$15}" /proc/$pid/stat); (( b - a <= 1 ))'
echo "MEMORY $(awk '/^Pss:/ { print $2 }' /proc/"$(pgrep -u sam -x nexora-night)"/smaps_rollup) kB for the night mode"
check 'killed by the end of the session: the screen is normal again' 'pkill -TERM -u sam -x nexora-night; until_true 5 "[[ \$(runs) == 0 ]]" && eval "$plain"'
check 'the next session has it back' 'sam sh -c "nexora-night >/dev/null 2>&1 &"; until_true 8 "$warm"'
check 'off: normal colours, and the program is gone' 'put display.night false; until_true 8 "[[ \$(runs) == 0 ]]" && eval "$plain"'
check 'bad values are refused' '! put display.night-from 24 && ! put display.night-warmth 100 && ! sam nexora-night nothing'
exit "$failed"
