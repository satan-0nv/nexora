set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
ARCHISO_PROFILE="${NEXORA_ARCHISO_PROFILE:-/usr/share/archiso/configs/releng}"
BUILD_ROOT="$ROOT/.build"
BUILD_PROFILE="$BUILD_ROOT/profile"
WORK_DIR="$BUILD_ROOT/work"
OUT_DIR="$ROOT/out"

# shellcheck source=scripts/editions.sh
source "$ROOT/scripts/editions.sh"

EDITION="${NEXORA_EDITION:-$NEXORA_DEFAULT_EDITION}"
usage() { echo "Usage: build-iso.sh [--edition ${NEXORA_EDITIONS[*]}]" >&2; }
while (( $# )); do
    case "$1" in
        --edition)
            (( $# >= 2 )) || { usage; exit 2; }
            EDITION="$2"; shift 2 ;;
        --edition=*) EDITION="${1#--edition=}"; shift ;;
        -h|--help) usage; exit 0 ;;
        *) usage; exit 2 ;;
    esac
done
nexora_edition_layers "$EDITION" >/dev/null || { echo "Unknown edition: $EDITION" >&2; usage; exit 2; }
mapfile -t LAYERS < <(nexora_edition_layers "$EDITION")
DISPLAY_MANAGER="$(nexora_edition_display_manager "$EDITION")"

# Building as root is refused unless explicitly allowed. NEXORA_ALLOW_ROOT=1 is
# meant only for disposable CI containers where user namespaces are unavailable.
as_root=0
if [[ "$EUID" -eq 0 ]]; then
    if [[ "${NEXORA_ALLOW_ROOT:-0}" != 1 ]]; then
        echo "Do not run this script with sudo. mkarchiso supports unprivileged builds." >&2
        exit 1
    fi
    as_root=1
fi

required_commands=(mkarchiso awk sed)
(( as_root )) || required_commands+=(unshare)
for command in "${required_commands[@]}"; do
    command -v "$command" >/dev/null 2>&1 || { echo "Missing $command. Install archiso and the required base tools." >&2; exit 1; }
done

if (( ! as_root )) && ! unshare --user --map-root-user true >/dev/null 2>&1; then
    echo "User namespaces are unavailable. Enable unprivileged user namespaces or consult the Archiso build documentation." >&2
    exit 1
fi
[[ -d "$ARCHISO_PROFILE" ]] || { echo "Install archiso: releng profile missing at $ARCHISO_PROFILE" >&2; exit 1; }

if [[ -L "$BUILD_ROOT" ]]; then
    echo "Refusing to use a symlink as the build directory: $BUILD_ROOT" >&2
    exit 1
fi
# mkarchiso caches completed stages in its work directory. Start clean so edits
# to package lists and airootfs files cannot be hidden by stale stage markers.
rm -rf -- "$BUILD_ROOT"
mkdir -p "$BUILD_PROFILE" "$WORK_DIR" "$OUT_DIR"
cp -a "$ARCHISO_PROFILE/." "$BUILD_PROFILE/"

nexora_edition_packages "$ROOT" "$EDITION" > "$BUILD_ROOT/packages.nexora"
awk '
    /^[[:space:]]*$/ || /^[[:space:]]*#/ { print; next }
    !seen[$1]++ { print }
' "$BUILD_PROFILE/packages.x86_64" "$BUILD_ROOT/packages.nexora" > "$BUILD_PROFILE/packages.x86_64.new"
mv "$BUILD_PROFILE/packages.x86_64.new" "$BUILD_PROFILE/packages.x86_64"

# Common files first, then each layer of the edition on top.
cp -a "$ROOT/profile/airootfs/." "$BUILD_PROFILE/airootfs/"
for layer in "${LAYERS[@]}"; do
    if [[ -d "$ROOT/profile/layers/$layer/airootfs" ]]; then
        cp -a "$ROOT/profile/layers/$layer/airootfs/." "$BUILD_PROFILE/airootfs/"
    fi
done

nexora_stage_icons "$BUILD_PROFILE/airootfs"
nexora_stage_interpreter "$BUILD_PROFILE/airootfs"
[[ "$EDITION" != full ]] || nexora_stage_plasma_wallpapers "$BUILD_PROFILE/airootfs"

# Tells create-live-user which session to log into, and the user which edition
# is running.
mkdir -p "$BUILD_PROFILE/airootfs/etc/nexora"
nexora_edition_conf "$EDITION" > "$BUILD_PROFILE/airootfs/etc/nexora/edition.conf"

# What the installer needs: the package list and the NEXORA packages.
PACKAGES_DIR="${NEXORA_PACKAGES_DIR:-$ROOT/out/packages}"
shopt -s nullglob
find_packages() {
    nexora_packages=("$PACKAGES_DIR"/nexora-[0-9]*.pkg.tar.zst "$PACKAGES_DIR"/nexora-apps-[0-9]*.pkg.tar.zst "$PACKAGES_DIR/nexora-desktop-$EDITION"-[0-9]*.pkg.tar.zst)
    # The larger window of the antivirus: too heavy for Lite.
    [[ "$EDITION" == lite ]] || nexora_packages+=("$PACKAGES_DIR"/nexora-antivirus-app-[0-9]*.pkg.tar.zst)
}
expected=4; [[ "$EDITION" != lite ]] || expected=3
find_packages
if (( ${#nexora_packages[@]} == 0 && ! as_root )); then
    bash "$ROOT/scripts/build-packages.sh"
    find_packages
fi
(( ${#nexora_packages[@]} == expected )) || {
    echo "Expected the $expected NEXORA packages of $EDITION in $PACKAGES_DIR. Run scripts/build-packages.sh first." >&2
    exit 1
}
DATA="$BUILD_PROFILE/airootfs/usr/share/nexora"
mkdir -p "$DATA/lists" "$DATA/packages"
nexora_edition_target_packages "$ROOT" "$EDITION" > "$DATA/lists/$EDITION.list"
cp -- "${nexora_packages[@]}" "$DATA/packages/"
# The native `nexora` tool also runs in the live session.
for package in "${nexora_packages[@]:0:2}"; do tar -xf "$package" -C "$BUILD_PROFILE/airootfs" usr; done

# Preserve current upstream releng permissions and extend them for NEXORA files.
profiledef="$BUILD_PROFILE/profiledef.sh"
set_profile_value() {
    local key="$1" value="$2"
    grep -Eq "^${key}=" "$profiledef" || { echo "Could not update ${key} in ${profiledef}" >&2; exit 1; }
    sed -i -E "0,/^${key}=.*/s||${key}=\"${value}\"|" "$profiledef"
}
set_profile_value iso_name nexora
set_profile_value iso_label NEXORA
set_profile_value iso_publisher "NEXORA Linux Project"
set_profile_value iso_application "NEXORA Linux Live/Install Image (${EDITION})"
# The standard edition keeps the plain name; the others say which one they are.
[[ "$EDITION" == standard ]] || set_profile_value iso_name "nexora-${EDITION}"
set_profile_value iso_version 2.0.0
set_profile_value install_dir nexora

# The live system reads every program from this compressed image. zstd unpacks
# several times faster than the default xz, for a slightly larger ISO.
grep -q '^airootfs_image_tool_options=' "$profiledef" || { echo "Could not set the image compression in $profiledef" >&2; exit 1; }
printf "\nairootfs_image_type=squashfs\nairootfs_image_tool_options=('-comp' 'zstd' '-Xcompression-level' '19' '-b' '512K')\n" >> "$profiledef"

executables=(/usr/bin/nexora /usr/bin/nexora-{vpn,vpn-center,terminal} /usr/lib/NetworkManager/dispatcher.d/90-nexora-vpn)
while IFS= read -r path; do
    executables+=("${path#"$BUILD_PROFILE/airootfs"}")
done < <(find "$BUILD_PROFILE/airootfs/usr/local/bin" "$BUILD_PROFILE/airootfs/usr/local/lib/nexora" -type f -name '[a-z]*' \
    -not -name '*.sh' | sort)
{
    printf '\n# NEXORA-specific permissions.\nfile_permissions+=(\n'
    for path in "${executables[@]}"; do
        # Only files this edition actually ships.
        [[ -f "$BUILD_PROFILE/airootfs$path" ]] || continue
        printf '  ["%s"]="0:0:755"\n' "$path"
    done
    printf ')\n'
} >> "$profiledef"

# releng is a rescue image: it starts servers and a second and third network
# manager. NetworkManager alone runs the network here; the rest only costs
# memory and boot time, and an SSH server has no place on a desktop.
UNITS="$BUILD_PROFILE/airootfs/etc/systemd/system"
for unit in cloud-init.target.wants dbus-org.freedesktop.ModemManager1.service dbus-org.freedesktop.network1.service \
            multi-user.target.wants/{choose-mirror,iwd,livecd-talk,ModemManager,sshd,systemd-networkd}.service \
            network-online.target.wants/systemd-networkd-wait-online.service \
            sockets.target.wants/{pcscd,systemd-networkd}.socket \
            sysinit.target.wants/systemd-time-wait-sync.service; do
    rm -rf -- "${UNITS:?}/$unit"
done

WANTS="$BUILD_PROFILE/airootfs/etc/systemd/system/multi-user.target.wants"
mkdir -p "$WANTS"
for service in NetworkManager.service bluetooth.service "$DISPLAY_MANAGER.service" nexora-live-user.service nexora-firewall.service; do
    case "$service" in
        nexora-*.service) target="/etc/systemd/system/$service" ;;
        *) target="/usr/lib/systemd/system/$service" ;;
    esac
    ln -sfn "$target" "$WANTS/$service"
done
# power-profiles-daemon starts after multi-user.target: started by it, the two
# would wait for each other and systemd would drop one.
mkdir -p "$UNITS/graphical.target.wants"
ln -sfn /usr/lib/systemd/system/power-profiles-daemon.service "$UNITS/graphical.target.wants/power-profiles-daemon.service"
ln -sfn /etc/systemd/system/nexora-auto-performance.service "$UNITS/graphical.target.wants/nexora-auto-performance.service"
# The live session needs the memory guard even more: it has no swap on disk.
ln -sfn /usr/lib/systemd/system/earlyoom.service "$WANTS/earlyoom.service"

# A live system writes into RAM, and archiso caps that space at 256 MB: a
# browser cache or one installed package fills it and applications crash. Raise
# the cap to half of the RAM on every boot entry (it is only used as needed).
# copytoram=n: by default a USB boot also copies the whole image into memory.
boot_configs=()
for dir in syslinux grub efiboot/loader/entries; do
    [[ -d "$BUILD_PROFILE/$dir" ]] || continue
    while IFS= read -r file; do
        boot_configs+=("$file")
    done < <(grep -rl 'archisobasedir=' "$BUILD_PROFILE/$dir" || true)
done
(( ${#boot_configs[@]} )) || { echo "No boot entry found in the releng profile; cannot set cow_spacesize." >&2; exit 1; }
sed -i -E '/archisobasedir=/ s/archisobasedir=/cow_spacesize=50% copytoram=n archisobasedir=/' "${boot_configs[@]}"

# Boot screen of the live system (Escape shows the messages). The entries for
# the screen reader keep the plain start-up.
sed -i -E '/archisobasedir=/ { /accessibility=on/! s/archisobasedir=/quiet splash archisobasedir=/ }' "${boot_configs[@]}"
# The menu names this system, and offers a basic display for the graphics cards
# whose driver leaves the screen black.
sed -i 's/Arch Linux install medium/NEXORA Linux/' "${boot_configs[@]}"
entries="$BUILD_PROFILE/efiboot/loader/entries"
sed -E -e 's/^(title .*)$/\1 - affichage de secours/' -e 's/^sort-key .*/sort-key 01b/' -e 's/quiet splash/nomodeset/' \
    "$entries/01-archiso-linux.conf" > "$entries/01b-nexora-safe.conf"
grep -q nomodeset "$entries/01b-nexora-safe.conf" || { echo "The basic display entry is wrong" >&2; exit 1; }
initcpio="$BUILD_PROFILE/airootfs/etc/mkinitcpio.conf.d/archiso.conf"
grep -Eq '^HOOKS=\(base udev ' "$initcpio" || { echo "Unexpected HOOKS in $initcpio" >&2; exit 1; }
sed -i 's/^HOOKS=(base udev /HOOKS=(base udev plymouth /' "$initcpio"
mkdir -p "$BUILD_PROFILE/airootfs/etc/plymouth"
printf '[Daemon]\nTheme=nexora\nShowDelay=0\n' > "$BUILD_PROFILE/airootfs/etc/plymouth/plymouthd.conf"

bash -n "$BUILD_PROFILE/profiledef.sh"
mkarchiso -v -r -w "$WORK_DIR" -o "$OUT_DIR" "$BUILD_PROFILE"
printf '\nBuild complete. ISO output: %s\n' "$OUT_DIR"
