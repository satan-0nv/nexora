#!/usr/bin/env bash
# Checks that the live-only privileges are generated only on the live ISO,
# with the right modes, and never left half-written. Uses stub system tools.
set -euo pipefail

script="$1"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
failed=0

fail() { printf 'FAIL %s\n' "$1" >&2; failed=1; }
ok() { printf 'ok   %s\n' "$1"; }

stubs="$work/stubs"
mkdir -p "$stubs"
cat >"$stubs/id" <<'STUB'
#!/usr/bin/env bash
[[ "${STUB_USER_EXISTS:-0}" == 1 ]]
STUB
cat >"$stubs/getent" <<'STUB'
#!/usr/bin/env bash
exit 0
STUB
cat >"$stubs/groupadd" <<'STUB'
#!/usr/bin/env bash
printf 'groupadd %s\n' "$*" >>"$STUB_LOG"
STUB
cat >"$stubs/useradd" <<'STUB'
#!/usr/bin/env bash
printf '%s\n' "$*" >>"$STUB_LOG"
STUB
cat >"$stubs/visudo" <<'STUB'
#!/usr/bin/env bash
[[ "${STUB_VISUDO_FAIL:-0}" != 1 ]]
STUB
chmod +x "$stubs"/*

mode() { stat -c %a "$1" 2>/dev/null || stat -f %Lp "$1"; }

# 1. Installed system (no live marker): nothing is created.
env_run() { env NEXORA_TEST=1 PATH="$stubs:$PATH" STUB_LOG="$work/useradd.log" NEXORA_ETC="$work/etc" \
    NEXORA_LIVE_MARKER="$work/marker" "$@" bash "$script" 2>/dev/null; }
if env_run; then ok 'installed system: exits cleanly'; else fail 'installed system: should exit 0'; fi
[[ ! -e "$work/etc/sudoers.d/10-nexora-live" && ! -e "$work/etc/polkit-1" && ! -e "$work/useradd.log" \
   && ! -e "$work/etc/lightdm/lightdm.conf.d/60-nexora-live-autologin.conf" ]] \
    && ok 'installed system: no sudoers rule, no user' || fail 'installed system got live privileges'

# 2. Live system.
mkdir -p "$work/marker"
env_run && ok 'live: runs' || fail 'live: script failed'
sudoers="$work/etc/sudoers.d/10-nexora-live"
autologin="$work/etc/lightdm/lightdm.conf.d/60-nexora-live-autologin.conf"
[[ "$(mode "$sudoers")" == 440 ]] && ok 'live: sudoers mode 0440' || fail "live: sudoers mode is $(mode "$sudoers")"
grep -q '^nexora-live ALL=(ALL:ALL) NOPASSWD: ALL$' "$sudoers" && ok 'live: sudoers rule content' || fail 'live: sudoers content'
grep -q '^autologin-user=nexora-live$' "$autologin" && ok 'live: autologin written' || fail 'live: autologin content'
grep -q '"lock".*"enabled" type="bool" value="false"' "$work/etc/xdg/xfce4/xfconf/xfce-perchannel-xml/xfce4-screensaver.xml" \
    && ok 'live: the screen never locks' || fail 'live: screen lock is not disabled'
grep -q -- '--create-home' "$work/useradd.log" && ok 'live: user created' || fail 'live: useradd not called'

grep -q 'subject.user == "nexora-live" && subject.local && subject.active' "$work/etc/polkit-1/rules.d/10-nexora-live.rules" \
    && ok 'live: windows can ask for administrator rights' || fail 'live: polkit rule content'

# 3. Idempotent: existing user is not created twice.
: >"$work/useradd.log"
env NEXORA_TEST=1 STUB_USER_EXISTS=1 PATH="$stubs:$PATH" STUB_LOG="$work/useradd.log" NEXORA_ETC="$work/etc" \
    NEXORA_LIVE_MARKER="$work/marker" bash "$script" 2>/dev/null
[[ ! -s "$work/useradd.log" ]] && ok 'live: second run does not recreate the user' || fail 'live: user created twice'

# 4. An invalid sudoers rule must abort and leave nothing behind.
rm -rf "$work/etc"
if env NEXORA_TEST=1 STUB_VISUDO_FAIL=1 STUB_USER_EXISTS=1 PATH="$stubs:$PATH" STUB_LOG="$work/useradd.log" \
    NEXORA_ETC="$work/etc" NEXORA_LIVE_MARKER="$work/marker" bash "$script" 2>/dev/null; then
    fail 'visudo failure was ignored'
else
    ok 'visudo failure aborts the script'
fi
leftovers="$(find "$work/etc" -type f 2>/dev/null | wc -l)"
[[ "$leftovers" -eq 0 ]] && ok 'no sudoers or temporary file left behind' || fail "$leftovers file(s) left behind"

# 5. Fail closed when visudo is missing: no rule may be installed unvalidated.
#    A PATH holding only the tools the script needs (and no visudo) is built.
rm -rf "$work/etc"
minbin="$work/minbin"
mkdir -p "$minbin"
for tool in mktemp cat chmod mv rm mkdir; do
    ln -s "$(command -v "$tool")" "$minbin/$tool"
done
cp "$stubs/id" "$stubs/getent" "$stubs/useradd" "$stubs/groupadd" "$minbin/"
if env NEXORA_TEST=1 STUB_USER_EXISTS=1 PATH="$minbin" STUB_LOG="$work/useradd.log" \
    NEXORA_ETC="$work/etc" NEXORA_LIVE_MARKER="$work/marker" "$(command -v bash)" "$script" 2>/dev/null; then
    fail 'script succeeded without visudo'
elif [[ -e "$work/etc/sudoers.d/10-nexora-live" ]]; then
    fail 'sudoers rule installed without visudo'
else
    ok 'no unvalidated sudoers rule without visudo (fails closed)'
fi

# 6. Test overrides are ignored unless NEXORA_TEST=1 (the script runs as root).
rm -rf "$work/etc"
env STUB_USER_EXISTS=1 PATH="$stubs:$PATH" STUB_LOG="$work/useradd.log" NEXORA_ETC="$work/etc" \
    NEXORA_LIVE_MARKER="$work/marker" bash "$script" >/dev/null 2>&1 || true
[[ ! -e "$work/etc" ]] && ok 'overrides ignored without NEXORA_TEST=1' || fail 'overrides honoured without NEXORA_TEST=1'

# 7. The full edition logs into Plasma through SDDM.
rm -rf "$work/etc"
mkdir -p "$work/etc/nexora"
printf 'EDITION=full\nDISPLAY_MANAGER=sddm\nSESSION=plasma\n' >"$work/etc/nexora/edition.conf"
env_run STUB_USER_EXISTS=1 && ok 'full edition: runs' || fail 'full edition: script failed'
sddm_conf="$work/etc/sddm.conf.d/60-nexora-live-autologin.conf"
grep -q '^User=nexora-live$' "$sddm_conf" && grep -q '^Session=plasma$' "$sddm_conf" \
    && ok 'full edition: SDDM autologin into Plasma' || fail 'full edition: SDDM autologin content'
grep -q '^Autolock=false$' "$work/etc/xdg/kscreenlockerrc" && ok 'full edition: the screen never locks' || fail 'full edition: screen lock'
[[ ! -e "$work/etc/lightdm" ]] && ok 'full edition: no LightDM file' || fail 'full edition wrote LightDM config'

# 8. Unknown values in the edition file are refused and nothing is granted.
rm -rf "$work/etc"
mkdir -p "$work/etc/nexora"
printf 'DISPLAY_MANAGER=sddm\nSESSION=$(touch %s/pwned)\n' "$work" >"$work/etc/nexora/edition.conf"
if env_run STUB_USER_EXISTS=1; then fail 'unknown session accepted'; else ok 'unknown session refused'; fi
[[ ! -e "$work/pwned" && ! -e "$work/etc/sudoers.d/10-nexora-live" ]] \
    && ok 'edition file is never executed and grants nothing' || fail 'edition file had side effects'

exit "$failed"
