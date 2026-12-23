set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
TEMP_ROOT="$(mktemp -d)"
trap 'rm -rf -- "$TEMP_ROOT"' EXIT
PROJECT="$TEMP_ROOT/project"
PROFILE="$TEMP_ROOT/releng"
MOCK_BIN="$TEMP_ROOT/bin"
mkdir -p "$PROJECT" "$PROFILE/airootfs/etc/systemd/system" "$MOCK_BIN"
# Only what the build reads; out/ can hold gigabytes of ISO images.
cp -a "$ROOT/scripts" "$ROOT/profile" "$PROJECT/"

cat > "$PROFILE/profiledef.sh" <<'PROFILE'
iso_name="archlinux"
iso_label="ARCH"
iso_publisher="Arch Linux"
iso_application="Arch Linux Live"
iso_version="2026.01.01"
install_dir="arch"
airootfs_image_type="squashfs"
airootfs_image_tool_options=('-comp' 'xz')
bootmodes=('bios.syslinux' 'uefi.systemd-boot')
declare -A file_permissions=( ["/etc/shadow"]="0:0:400" )
PROFILE
cat > "$PROFILE/packages.x86_64" <<'PACKAGES'
base
archinstall
wpa_supplicant
PACKAGES

# Services releng starts that a desktop must not.
units="$PROFILE/airootfs/etc/systemd/system"
mkdir -p "$units"/{multi-user,sockets,cloud-init}.target.wants
touch "$units"/multi-user.target.wants/{sshd,iwd,systemd-networkd,ModemManager,systemd-resolved}.service \
      "$units/sockets.target.wants/systemd-networkd.socket" "$units/cloud-init.target.wants/cloud-config.service"

# Stand-ins for the NEXORA packages the ISO carries for the installer.
mkdir -p "$PROJECT/out/packages" "$TEMP_ROOT/pkg/usr/bin"
echo native > "$TEMP_ROOT/pkg/usr/bin/nexora"
for name in nexora-2.0.0-1-x86_64 nexora-apps-2.0.0-1-x86_64 nexora-desktop-{lite,standard,full}-2.0.0-1-any; do
    tar -cf "$PROJECT/out/packages/$name.pkg.tar.zst" -C "$TEMP_ROOT/pkg" usr
done

# The three kinds of boot entry the releng profile ships.
mkdir -p "$PROFILE/syslinux" "$PROFILE/grub" "$PROFILE/efiboot/loader/entries"
echo 'APPEND archisobasedir=%INSTALL_DIR% %KERNEL_PARAMS%' > "$PROFILE/syslinux/archiso_sys-linux.cfg"
echo '    linux /vmlinuz-linux archisobasedir=%INSTALL_DIR% %KERNEL_PARAMS%' > "$PROFILE/grub/grub.cfg"
echo 'options  archisobasedir=%INSTALL_DIR% %KERNEL_PARAMS%' > "$PROFILE/efiboot/loader/entries/01-archiso-linux.conf"
echo 'options  archisobasedir=%INSTALL_DIR% accessibility=on %KERNEL_PARAMS%' > "$PROFILE/efiboot/loader/entries/02-archiso-speech-linux.conf"
mkdir -p "$PROFILE/airootfs/etc/mkinitcpio.conf.d"
echo 'HOOKS=(base udev microcode archiso block filesystems keyboard)' > "$PROFILE/airootfs/etc/mkinitcpio.conf.d/archiso.conf"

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

# shellcheck source=scripts/editions.sh
source "$MOCK_PROJECT/scripts/editions.sh"
source "$profile/airootfs/etc/nexora/edition.conf"
while IFS= read -r package; do
    grep -Fxq "$package" "$profile/packages.x86_64" || {
        echo "[$EDITION] missing required package in generated profile: $package" >&2
        exit 1
    }
done < <(nexora_edition_required_packages "$EDITION")
[[ "$(grep -Fxc archinstall "$profile/packages.x86_64")" -eq 1 ]]
grep -Fxq wpa_supplicant "$profile/packages.x86_64"
for package in python python-pip python-virtualenv python-pipx; do
    ! grep -Fxq "$package" "$profile/packages.x86_64" || { echo "Python is not a default application: $package" >&2; exit 1; }
done

data="$profile/airootfs/usr/share/nexora"
[[ "$(ls "$data/packages" | wc -l)" -eq 3 && -f "$data/packages/nexora-desktop-$EDITION-2.0.0-1-any.pkg.tar.zst" ]]
grep -Fxq firefox "$data/lists/$EDITION.list"
! grep -Fxq archinstall "$data/lists/$EDITION.list"
[[ -f "$profile/airootfs/usr/bin/nexora" ]]
# Without its first line, a script does not start from the menu or systemd.
for script in "$profile"/airootfs/usr/local/bin/* "$profile"/airootfs/usr/local/lib/nexora/[a-z]*; do
    [[ ! -f "$script" || "$(head -c 2 "$script")" == '#!' ]] || { echo "No interpreter line: $script" >&2; exit 1; }
done
grep -Fq '["/usr/local/bin/nexora-install"]="0:0:755"' "$profile/profiledef.sh"
grep -Fq '["/usr/local/lib/nexora/shim/reboot"]="0:0:755"' "$profile/profiledef.sh"
grep -Fq '["/usr/bin/nexora"]="0:0:755"' "$profile/profiledef.sh"

for entry in syslinux/archiso_sys-linux.cfg grub/grub.cfg efiboot/loader/entries/01-archiso-linux.conf; do
    [[ "$(grep -o 'cow_spacesize=50%' "$profile/$entry" | wc -l)" -eq 1 ]] || { echo "cow_spacesize missing in $entry" >&2; exit 1; }
    [[ "$(grep -o 'quiet splash' "$profile/$entry" | wc -l)" -eq 1 ]] || { echo "Boot screen missing in $entry" >&2; exit 1; }
    grep -q "copytoram=n" "$profile/$entry" || { echo "copytoram=n missing in $entry" >&2; exit 1; }
done
! grep -q splash "$profile/efiboot/loader/entries/02-archiso-speech-linux.conf" || { echo "The screen reader entry must stay plain" >&2; exit 1; }
grep -q '^HOOKS=(base udev plymouth ' "$profile/airootfs/etc/mkinitcpio.conf.d/archiso.conf" || { echo "Plymouth is missing from the live boot image" >&2; exit 1; }

wants="$profile/airootfs/etc/systemd/system/multi-user.target.wants"
panel="$profile/airootfs/etc/skel/.config/xfce4/xfconf/xfce-perchannel-xml/xfce4-panel.xml"
for unit in multi-user.target.wants/{sshd,iwd,systemd-networkd,ModemManager}.service sockets.target.wants/systemd-networkd.socket cloud-init.target.wants; do
    [[ ! -e "$wants/../$unit" ]] || { echo "Unwanted live service: $unit" >&2; exit 1; }
done
[[ -e "$wants/systemd-resolved.service" ]]
[[ -L "$wants/../graphical.target.wants/nexora-auto-performance.service" && ! -L "$wants/nexora-auto-performance.service" ]] || { echo "nexora-auto-performance must start with graphical.target" >&2; exit 1; }
case "$EDITION" in
    lite)
        [[ -e "$wants/lightdm.service" || -L "$wants/lightdm.service" ]]
        grep -q 'value="docklike"' "$panel"
        ! grep -Eq 'value="(systemload|netload)"' "$panel"
        [[ -f "$profile/airootfs/etc/firefox/policies/policies.json" ]]
        ! grep -Fxq xfce4-goodies "$profile/packages.x86_64"
        ! grep -Fxq plasma-desktop "$profile/packages.x86_64"
        ;;
    standard)
        [[ -L "$wants/lightdm.service" || -e "$wants/lightdm.service" ]]
        grep -q 'value="docklike"' "$panel"
        [[ -f "$profile/airootfs/etc/xdg/xfce4/panel/docklike.rc" ]]
        ! grep -Fxq plasma-desktop "$profile/packages.x86_64"
        ;;
    full)
        [[ -L "$wants/sddm.service" || -e "$wants/sddm.service" ]]
        [[ ! -e "$wants/lightdm.service" && ! -L "$wants/lightdm.service" ]]
        [[ -f "$profile/airootfs/usr/share/plasma/look-and-feel/org.nexora.desktop/contents/layouts/org.kde.plasma.desktop-layout.js" ]]
        [[ ! -e "$panel" ]]
        ! grep -Fxq xfce4 "$profile/packages.x86_64"
        ! grep -rqs "^\[Autologin\]" "$profile/airootfs/etc/sddm.conf.d" || { echo "Static autologin shipped in image" >&2; exit 1; }
        ;;
esac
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
    expected_name=nexora
    [[ "$EDITION" == standard ]] || expected_name="nexora-$EDITION"
    [[ "$iso_name" == "$expected_name" ]]
    [[ "$iso_label" == "NEXORA" ]]
    [[ "$install_dir" == "nexora" ]]
    [[ "${airootfs_image_tool_options[*]}" == "-comp zstd "* ]]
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
source "$profile/profiledef.sh"
touch "$out_dir/$iso_name-2.0.0-x86_64.iso"
echo "Mock mkarchiso validation passed."
MOCK
chmod +x "$MOCK_BIN/unshare" "$MOCK_BIN/mkarchiso"

run_build_checks() {
    export MOCK_PROJECT="$PROJECT"
    local build=(bash "$PROJECT/scripts/build-iso.sh") edition name
    for edition in lite standard full; do
        name=nexora
        [[ "$edition" == standard ]] || name="nexora-$edition"
        PATH="$MOCK_BIN:$PATH" NEXORA_ARCHISO_PROFILE="$PROFILE" "${build[@]}" --edition "$edition"
        [[ -f "$PROJECT/out/$name-2.0.0-x86_64.iso" ]]
    done

    # A second run must throw away stale mkarchiso stage markers.
    mkdir -p "$PROJECT/.build/work"
    touch "$PROJECT/.build/work/stale-stage-marker"
    PATH="$MOCK_BIN:$PATH" NEXORA_ARCHISO_PROFILE="$PROFILE" "${build[@]}"
    [[ ! -e "$PROJECT/.build/work/stale-stage-marker" ]]

    # Unknown editions are refused before anything is built.
    if PATH="$MOCK_BIN:$PATH" NEXORA_ARCHISO_PROFILE="$PROFILE" "${build[@]}" --edition nope >/dev/null 2>&1; then
        echo "An unknown edition was accepted" >&2
        exit 1
    fi
}

if (( EUID == 0 )); then
    command -v runuser >/dev/null 2>&1 || {
        echo "Run this test as an unprivileged user (runuser is unavailable)." >&2
        exit 1
    }
    chown -R nobody:nogroup "$TEMP_ROOT"
    runuser -u nobody -- env MOCK_BIN="$MOCK_BIN" PROFILE="$PROFILE" PROJECT="$PROJECT" \
        bash -c "set -euo pipefail; $(declare -f run_build_checks); run_build_checks"
else
    run_build_checks
fi

echo "Archiso profile integration checks passed."
