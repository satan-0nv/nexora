#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
TEMP_ROOT="$(mktemp -d)"
trap 'rm -rf -- "$TEMP_ROOT"' EXIT
PROJECT="$TEMP_ROOT/project"
PROFILE="$TEMP_ROOT/releng"
MOCK_BIN="$TEMP_ROOT/bin"
mkdir -p "$PROJECT" "$PROFILE/airootfs/etc/systemd/system" "$MOCK_BIN"
cp -a "$ROOT/." "$PROJECT/"

cat > "$PROFILE/profiledef.sh" <<'PROFILE'
iso_name="archlinux"
iso_label="ARCH"
iso_publisher="Arch Linux"
iso_application="Arch Linux Live"
iso_version="2026.01.01"
install_dir="arch"
bootmodes=('bios.syslinux' 'uefi.systemd-boot')
declare -A file_permissions=( ["/etc/shadow"]="0:0:400" )
PROFILE
cat > "$PROFILE/packages.x86_64" <<'PACKAGES'
base
archinstall
wpa_supplicant
PACKAGES

cat > "$MOCK_BIN/unshare" <<'MOCK'
#!/usr/bin/env bash
# This stub only bypasses the user-namespace capability probe in this test.
exit 0
MOCK
cat > "$MOCK_BIN/mkarchiso" <<'MOCK'
#!/usr/bin/env bash
set -euo pipefail
profile="${!#}"
[[ -f "$profile/profiledef.sh" && -f "$profile/packages.x86_64" ]]
[[ " $* " == *" -r "* ]]
[[ " $* " == *" -w "* ]]
[[ " $* " == *" -o "* ]]
bash -n "$profile/profiledef.sh"

required=(firefox xfce4 archinstall thunar mousepad evince galculator parole)
for package in "${required[@]}"; do
    grep -Fxq "$package" "$profile/packages.x86_64" || {
        echo "Missing required package in generated profile: $package" >&2
        exit 1
    }
done
[[ "$(grep -Fxc archinstall "$profile/packages.x86_64")" -eq 1 ]]
for package in python python-pip python-virtualenv python-pipx; do
    ! grep -Fxq "$package" "$profile/packages.x86_64" || { echo "Python is not a default application: $package" >&2; exit 1; }
done
[[ -x "$profile/airootfs/usr/local/bin/nexora-performance" ]]
[[ -x "$profile/airootfs/usr/local/lib/nexora/create-live-user" ]]
# Live-only privileges must be generated at boot, never shipped in the image.
[[ ! -e "$profile/airootfs/etc/sudoers.d/10-nexora-live" ]] || { echo "Static live sudoers rule shipped in image" >&2; exit 1; }
! grep -rqs "autologin-user" "$profile/airootfs/etc/lightdm" || { echo "Static autologin shipped in image" >&2; exit 1; }
grep -q '^ConditionPathExists=/run/archiso$' "$profile/airootfs/etc/systemd/system/nexora-live-user.service"
[[ "$(readlink "$profile/airootfs/etc/systemd/system/multi-user.target.wants/NetworkManager.service")" == "/usr/lib/systemd/system/NetworkManager.service" ]]

(
    declare -A file_permissions=()
    source "$profile/profiledef.sh"
    [[ "$iso_name" == "nexora" ]]
    [[ "$iso_label" == "NEXORA" ]]
    [[ "$install_dir" == "nexora" ]]
    [[ "${file_permissions[/usr/local/lib/nexora/create-live-user]}" == "0:0:755" ]]
)

out_dir=""
while (( $# )); do
    case "$1" in
        -o) out_dir="$2"; shift 2 ;;
        *) shift ;;
    esac
done
[[ -n "$out_dir" ]]
mkdir -p "$out_dir"
touch "$out_dir/nexora-2.0.0-x86_64.iso"
echo "Mock mkarchiso validation passed."
MOCK
chmod +x "$MOCK_BIN/unshare" "$MOCK_BIN/mkarchiso"

run_build_checks() {
    PATH="$MOCK_BIN:$PATH" NEXORA_ARCHISO_PROFILE="$PROFILE" "$PROJECT/scripts/build-iso.sh"
    [[ -f "$PROJECT/out/nexora-2.0.0-x86_64.iso" ]]

    # A second run must throw away stale mkarchiso stage markers.
    mkdir -p "$PROJECT/.build/work"
    touch "$PROJECT/.build/work/stale-stage-marker"
    PATH="$MOCK_BIN:$PATH" NEXORA_ARCHISO_PROFILE="$PROFILE" "$PROJECT/scripts/build-iso.sh"
    [[ ! -e "$PROJECT/.build/work/stale-stage-marker" ]]
}

if (( EUID == 0 )); then
    command -v runuser >/dev/null 2>&1 || {
        echo "Run this test as an unprivileged user (runuser is unavailable)." >&2
        exit 1
    }
    chown -R nobody:nogroup "$TEMP_ROOT"
    runuser -u nobody -- env MOCK_BIN="$MOCK_BIN" PROFILE="$PROFILE" PROJECT="$PROJECT" bash -c '        PATH="$MOCK_BIN:$PATH" NEXORA_ARCHISO_PROFILE="$PROFILE" "$PROJECT/scripts/build-iso.sh" &&         test -f "$PROJECT/out/nexora-2.0.0-x86_64.iso" &&         mkdir -p "$PROJECT/.build/work" && touch "$PROJECT/.build/work/stale-stage-marker" &&         PATH="$MOCK_BIN:$PATH" NEXORA_ARCHISO_PROFILE="$PROFILE" "$PROJECT/scripts/build-iso.sh" &&         test ! -e "$PROJECT/.build/work/stale-stage-marker"'
else
    run_build_checks
fi

echo "Archiso profile integration checks passed."
