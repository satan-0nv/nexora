# Changes every setting of the NEXORA window for real, in an open session, reads
# it back, then puts it back. Runs as the person whose session it is.
set -uo pipefail
failed=0 done=0 skipped=""
check() { if (eval "$2") >/dev/null 2>&1; then echo "ok   settings: $1"; else echo "FAIL settings: $1"; failed=1; fi; }
now() { nexora-settings get "$1" 2>&1; }

another() {
    local id="$1" kind="$2" low="$3" high="$4" value="$5" option
    case "$kind" in
        toggle) if [[ "$value" == true ]]; then echo false; else echo true; fi ;;
        number) option=$(( (${low%.*} + ${high%.*}) / 2 )); if [[ "$option" == "$value" ]]; then option=$((option + 1)); fi; echo "$option" ;;
        choice) nexora-settings choices "$id" | cut -f1 | grep -Fxv -- "$value" | head -n1 ;;
        font) if [[ "$value" == "Inter 12" ]]; then echo "Inter 11"; else echo "Inter 12"; fi ;;
        color) if [[ "$value" == "#7b5cd6" ]]; then echo "#d6457f"; else echo "#7b5cd6"; fi ;;
        picture) echo /usr/share/backgrounds/nexora/nexora-ocean.jpg ;;
        text) echo "Essai 1" ;;
    esac
}

nexora-settings list --machine >/tmp/settings.list || { echo "FAIL settings: the list"; exit 1; }
echo "SETTINGS $(wc -l </tmp/settings.list) here"
nexora-settings export /tmp/before.nexora >/dev/null
while IFS=$'\t' read -r id kind class low high value; do
    [[ "$class" == personal ]] || continue
    new="$(another "$id" "$kind" "$low" "$high" "$value")"
    if [[ -z "$new" ]]; then skipped+=" $id"; continue; fi
    if ! message="$(nexora-settings set "$id" "$new" 2>&1)"; then echo "FAIL settings: $id = $new: $message"; failed=1; continue; fi
    read_back="$(now "$id")"
    [[ "$read_back" == "$new" ]] || { echo "FAIL settings: $id: asked $new, got $read_back"; failed=1; }
    nexora-settings reset "$id" 2>/dev/null
    back="$(now "$id")"
    [[ -z "$value" || "$back" == "$value" ]] || { echo "FAIL settings: $id: was $value, put back $back"; failed=1; }
    done=$((done + 1))
done </tmp/settings.list
echo "SETTINGS $done changed, read and put back; only one choice installed:${skipped:- none}"
check 'at least 40 settings were tried' '(( done >= 40 ))'

nexora-settings set look.dark false; nexora-settings set windows.snap-width 33
nexora-settings export /tmp/mine.nexora >/dev/null
nexora-settings import /tmp/before.nexora | head -n 12
check 'a saved profile brings everything back' '[[ "$(now look.dark)" == true && "$(now windows.snap-width)" != 33 ]]'
printf '# NEXORA settings 1\nlook.wallpaper\t/etc/passwd%s\nfont.main\tInter\nwindows.snap-width\t99999\nwindows.buttons\t$(reboot)\nnothing\tx\nsystem.name\tstolen\n' "'); x('" >/tmp/bad.nexora
check 'a bad profile changes nothing' '[[ "$(nexora-settings import /tmp/bad.nexora | grep -c "^  ")" == 6 ]] && nexora-settings export /tmp/after.nexora && [[ -s /tmp/after.nexora && "$(</tmp/before.nexora)" == "$(</tmp/after.nexora)" ]]'
# What is different, if anything: comm is always there, diff is not.
comm -3 <(sort /tmp/before.nexora) <(sort /tmp/after.nexora)
check 'unknown settings are refused' '! nexora-settings set nothing 1 && ! nexora-settings set look.dark maybe'
if command -v plasma-apply-cursortheme >/dev/null; then plasma-apply-cursortheme --list-themes 2>&1 | head -n 8; grep -h -A9 "^.General" ~/.config/kdeglobals ~/.config/kdedefaults/kdeglobals | grep -E "Accent|Scheme"; fi
exit "$failed"
