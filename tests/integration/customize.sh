#!/usr/bin/env bash
# Runs nexora-customize with stub desktop programs and checks what it changes.
set -euo pipefail

script="$1"
layout="$2"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
failed=0
check() { if eval "$2"; then printf 'ok   %s\n' "$1"; else printf 'FAIL %s\n' "$1" >&2; failed=1; fi; }

stubs="$work/stubs"
export LOG="$work/log" ANSWERS="$work/answers"
mkdir -p "$stubs"
# yad: prints the next prepared answer; "close" (or none left) means cancelled.
cat >"$stubs/yad" <<'STUB'
#!/usr/bin/env bash
answer="$(head -n1 "$ANSWERS")"
sed -i 1d "$ANSWERS"
[[ -n "$answer" && "$answer" != close ]] || exit 1
printf '%s\n' "$answer"
STUB
cat >"$stubs/pgrep" <<'STUB'
#!/usr/bin/env bash
[[ "${STUB_PANEL_STUCK:-0}" == 1 && "${!#}" == xfce4-panel ]]
STUB
cat >"$stubs/sleep" <<'STUB'
#!/usr/bin/env bash
exit 0
STUB
for tool in pkill xfce4-panel xfconf-query xfce4-settings-manager; do
    printf '#!/usr/bin/env bash\nprintf "%s %%s\\n" "$*" >>"$LOG"\n' "$tool" >"$stubs/$tool"
done
chmod +x "$stubs"/*

run() {
    printf '%s\n' "$@" >"$ANSWERS"
    : >"$LOG"
    env -u XDG_CONFIG_HOME HOME="$work/home" PATH="$stubs:$PATH" bash "$script"
}

panel="$work/home/.config/xfce4/xfconf/xfce-perchannel-xml/xfce4-panel.xml"
backup="$work/home/.config/nexora/xfce4-panel.backup.xml"
mkdir -p "${panel%/*}"
echo original >"$panel"

run layout "$layout" close
check 'layout is applied' 'cmp -s "$layout" "$panel"'
check 'previous layout is backed up' '[[ "$(cat "$backup")" == original ]]'
check 'settings daemon is stopped before the change' 'grep -q "^pkill .*xfconfd" "$LOG"'

run layout "$backup" close
check 'previous layout can be restored' '[[ "$(cat "$panel")" == original ]]'
check 'restoring keeps the replaced layout' 'cmp -s "$layout" "$backup"'
check 'no temporary file left' '[[ -z "$(find "${panel%/*}" -name ".xfce4-panel.*")" ]]'

STUB_PANEL_STUCK=1 run layout "$layout" close close
check 'nothing changes when the panel does not stop' '[[ "$(cat "$panel")" == original ]]'

run light close
check 'light colors' 'grep -q "ThemeName -s Materia-light-compact" "$LOG"'
run all close
check 'opens the full settings' 'grep -q "^xfce4-settings-manager" "$LOG"'

exit "$failed"
