# The shield on a real Arch kernel: a small virtual machine starts with it, plays
# harmless copies of attacks on its own files, then ordinary work.
#   shield.sh linux|lts SHOTS
set -uo pipefail
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
kernel=linux; [[ "$1" != lts ]] || kernel=linux-lts
shots="$2"; mkdir -p "$shots"

# The other tests use the drivers of the machine outside. This one brings its own.
umount /usr/lib/modules 2>/dev/null || true
echo "::group::Packages"
sed -i '/^NoExtract/d' /etc/pacman.conf
pacman -Syu --noconfirm --needed base-devel meson gtk3 vte3 clang libbpf networkmanager polkit curl python git zip openssl openbsd-netcat \
    mkinitcpio "$kernel" qemu-system-x86 >/dev/null || exit 1
useradd -m builder
cp -r "$src" /home/builder/src && chown -R builder: /home/builder/src
runuser -u builder -- bash -c 'cd /home/builder/src/packaging/apps && PKGDEST=/tmp makepkg --force --nodeps' || exit 1
pacman -Udd --noconfirm /tmp/nexora-apps-*.pkg.tar.zst >/dev/null || exit 1
rm -rf /home/builder/src
echo "::endgroup::"

systemctl mask NetworkManager.service >/dev/null 2>&1
source "$src/tests/integration/machine.sh"
machine shield "$src/tests/integration/shield_probe.sh" 420
