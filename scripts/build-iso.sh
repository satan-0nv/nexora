#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
ARCHISO_PROFILE="${NEXORA_ARCHISO_PROFILE:-/usr/share/archiso/configs/releng}"
BUILD_ROOT="$ROOT/.build"
BUILD_PROFILE="$BUILD_ROOT/profile"
WORK_DIR="$BUILD_ROOT/work"
OUT_DIR="$ROOT/out"

if [[ "$EUID" -eq 0 ]]; then
    echo "Do not run this script with sudo. mkarchiso supports unprivileged builds." >&2
    exit 1
fi

for command in mkarchiso python3 unshare awk; do
    command -v "$command" >/dev/null 2>&1 || { echo "Missing $command. Install archiso and the required base tools." >&2; exit 1; }
done

if ! unshare --user --map-root-user true >/dev/null 2>&1; then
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
python3 - "$BUILD_PROFILE/profiledef.sh" <<'PY_PROFILE'
from pathlib import Path
import re
import sys

path = Path(sys.argv[1])
text = path.read_text(encoding="utf-8")
values = {
    "iso_name": 'iso_name="nexora"',
    "iso_label": 'iso_label="NEXORA"',
    "iso_publisher": 'iso_publisher="NEXORA Linux Project"',
    "iso_application": 'iso_application="NEXORA Linux Live/Install Image"',
    "iso_version": 'iso_version="0.1.0"',
    "install_dir": 'install_dir="nexora"',
}
for key, replacement in values.items():
    text, count = re.subn(rf"(?m)^{re.escape(key)}=.*$", lambda _match: replacement, text, count=1)
    if count != 1:
        raise SystemExit(f"Could not update {key} in {path}")
text += '''\n# NEXORA-specific permissions.\nfile_permissions+=(\n  ["/etc/sudoers.d/10-nexora-live"]="0:0:440"\n  ["/usr/local/lib/nexora/create-live-user"]="0:0:755"\n  ["/usr/local/bin/nexora-performance"]="0:0:755"\n)\n'''
path.write_text(text, encoding="utf-8")

PY_PROFILE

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
