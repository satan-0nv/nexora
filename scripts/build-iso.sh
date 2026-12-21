#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
ARCHISO_PROFILE="${NEXORA_ARCHISO_PROFILE:-/usr/share/archiso/configs/releng}"
BUILD_ROOT="$ROOT/.build"
BUILD_PROFILE="$BUILD_ROOT/profile"
WORK_DIR="$BUILD_ROOT/work"
OUT_DIR="$ROOT/out"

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

awk '
    /^[[:space:]]*$/ || /^[[:space:]]*#/ { print; next }
    !seen[$1]++ { print }
' "$BUILD_PROFILE/packages.x86_64" "$ROOT/profile/packages.x86_64" > "$BUILD_PROFILE/packages.x86_64.new"
mv "$BUILD_PROFILE/packages.x86_64.new" "$BUILD_PROFILE/packages.x86_64"
cp -a "$ROOT/profile/airootfs/." "$BUILD_PROFILE/airootfs/"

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
set_profile_value iso_application "NEXORA Linux Live/Install Image"
set_profile_value iso_version 2.0.0
set_profile_value install_dir nexora

cat >> "$profiledef" <<'PERMISSIONS'

# NEXORA-specific permissions.
file_permissions+=(
  ["/usr/local/lib/nexora/create-live-user"]="0:0:755"
  ["/usr/local/bin/nexora-performance"]="0:0:755"
)
PERMISSIONS

WANTS="$BUILD_PROFILE/airootfs/etc/systemd/system/multi-user.target.wants"
mkdir -p "$WANTS"
for service in NetworkManager.service bluetooth.service lightdm.service power-profiles-daemon.service nexora-live-user.service nexora-auto-performance.service; do
    case "$service" in
        nexora-live-user.service|nexora-auto-performance.service) target="/etc/systemd/system/$service" ;;
        *) target="/usr/lib/systemd/system/$service" ;;
    esac
    ln -sfn "$target" "$WANTS/$service"
done

bash -n "$BUILD_PROFILE/profiledef.sh"
mkarchiso -v -r -w "$WORK_DIR" -o "$OUT_DIR" "$BUILD_PROFILE"
printf '\nBuild complete. ISO output: %s\n' "$OUT_DIR"
