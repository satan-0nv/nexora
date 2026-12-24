# Builds the NEXORA packages into out/packages. Runs on Arch as a normal user
# (makepkg refuses root). Needs base-devel, meson, hwdata, systemd-libs, gtk3, vte3, clang, libbpf,
# rust, webkit2gtk-4.1. "--lite" leaves out what only Standard and Full install.
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
(( EUID != 0 )) || { echo "Run build-packages.sh as a normal user (makepkg refuses root)." >&2; exit 1; }
command -v makepkg >/dev/null 2>&1 || { echo "makepkg is missing: this script needs Arch Linux." >&2; exit 1; }

export PKGDEST="$ROOT/out/packages"
mkdir -p "$PKGDEST"
rm -f -- "$PKGDEST"/nexora-*.pkg.tar.zst "$PKGDEST"/nexora-*.pkg.tar.zst.sig
folders=(arch apps antivirus-app desktop)
[[ "${1:-}" != --lite ]] || folders=(arch apps desktop)
for package in "${folders[@]}"; do
    # --nodeps: the desktop packages depend on a whole desktop that is not
    # needed to put their files in an archive.
    (cd "$ROOT/packaging/$package" && makepkg --force --clean --nodeps)
done
ls -l "$PKGDEST"
