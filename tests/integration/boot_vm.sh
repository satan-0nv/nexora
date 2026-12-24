# Installs NEXORA on a virtual disk with the real installer, then really boots
# it in a virtual machine: menu, boot screen, disk password typed on an AZERTY
# keyboard, login, desktop, power off.
#   boot_vm.sh EDITION ENCRYPT FIRMWARE SHOTS     FIRMWARE: bios or uefi
# Run as root in a disposable privileged Arch container with /dev and /dev/kvm.
set -euo pipefail

edition="$1" encrypt="$2" firmware="$3" shots="$4"
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
work="$shots/work"
mkdir -p "$work" /mnt

echo "::group::Packages"
sed -i '/^NoExtract/d' /etc/pacman.conf
pacman -Syu --noconfirm --needed base-devel meson hwdata power-profiles-daemon systemd-libs gtk3 vte3 clang libbpf rust webkit2gtk-4.1 arch-install-scripts \
    cryptsetup dosfstools e2fsprogs gptfdisk perl python acpica qemu-system-x86 qemu-hw-display-virtio-vga qemu-hw-display-virtio-gpu edk2-ovmf >/dev/null
useradd -m builder
cp -r "$src" /home/builder/src
chown -R builder: /home/builder/src
runuser -u builder -- bash /home/builder/src/scripts/build-packages.sh $([[ "$edition" != lite ]] || echo --lite) >/dev/null
source "$src/scripts/editions.sh"
export NEXORA_DATA=/tmp/nexora-data
mkdir -p "$NEXORA_DATA/lists" "$NEXORA_DATA/packages"
nexora_edition_target_packages "$src" "$edition" >"$NEXORA_DATA/lists/$edition.list"
cp /home/builder/src/out/packages/nexora-{,apps-}[0-9]*.pkg.tar.zst "/home/builder/src/out/packages/nexora-desktop-$edition"-*.pkg.tar.zst "$NEXORA_DATA/packages/"
[[ "$edition" == lite ]] || cp /home/builder/src/out/packages/nexora-antivirus-app-*.pkg.tar.zst "$NEXORA_DATA/packages/"
echo "::endgroup::"

echo "::group::Installation"
export NEXORA_TEST=1 NEXORA_ETC=/etc NEXORA_LANGUAGE_TOOL="$src/profile/airootfs/usr/local/bin/nexora-language"
mkdir /tmp/lib
cp "$src"/profile/airootfs/usr/local/lib/nexora/{install-disk,apply-target} /tmp/lib/
chmod +x /tmp/lib/*
tool=/tmp/lib/install-disk
truncate -s 40G "$work/disk.img"
disk="$(losetup -fP --show "$work/disk.img")"
cleanup() {
    umount -R /mnt 2>/dev/null || true
    cryptsetup close nexora-root 2>/dev/null || true
    losetup -d "$disk" 2>/dev/null || true
}
trap cleanup EXIT
id="$(bash "$tool" --list | awk -F'\t' -v d="$disk" '$1 == d { print $5 }')"
printf '%s\n' "DISK=$disk" "DISK_ID=$id" "ENCRYPT=$encrypt" HOSTNAME=mon-pc USERNAME=sam LANGUAGE=fr KEYBOARD=fr \
    TIMEZONE=Europe/Paris "EDITION=$edition" NVIDIA=0 >"$work/config"
# Both passwords have letters that move between QWERTY and AZERTY.
printf 'azerty1\nwaza qm1\n' | bash "$tool" "$work/config" >"$shots/install.log" 2>&1 || { tail -40 "$shots/install.log"; exit 1; }
grep -E '^(@@|!!|==>)' "$shots/install.log"
sync; cleanup; trap - EXIT
echo "::endgroup::"

iasl -p "$work/battery" "$src/tests/fixtures/battery.asl" >/dev/null
python "$src/tests/integration/boot_vm.py" "$work/disk.img" "$shots" "$edition" "$encrypt" "$firmware"
