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

echo "::group::Machine"
version="$(ls /usr/lib/modules | sort -V | tail -n 1)"
echo 'MODULES=(virtio_pci virtio_blk ext4)
HOOKS=(base udev modconf block filesystems)' >/tmp/mkinitcpio.conf
mkinitcpio -c /tmp/mkinitcpio.conf -k "$version" -g "$shots/initrd" >/dev/null || true
cp "/usr/lib/modules/$version/vmlinuz" "$shots/kernel"
install -m755 "$src/tests/integration/shield_probe.sh" /usr/local/bin/shield-probe
cat >/etc/systemd/system/shield-probe.service <<'UNIT'
[Unit]
After=multi-user.target
[Service]
Type=oneshot
StandardOutput=tty
StandardError=tty
TTYPath=/dev/ttyS0
Environment=LANG=C.UTF-8 HOME=/root
ExecStart=/bin/bash /usr/local/bin/shield-probe
ExecStopPost=/usr/bin/systemctl poweroff --force
UNIT
mkdir -p /etc/systemd/system/graphical.target.wants
ln -sf /etc/systemd/system/shield-probe.service /etc/systemd/system/graphical.target.wants/
# The first start of a new Arch asks for the time zone, and nobody is there. The
# login screen would take the console away from the test.
systemctl mask systemd-firstboot.service serial-getty@ttyS0.service NetworkManager.service systemd-networkd-wait-online.service >/dev/null 2>&1
# The disk of the machine is this container, without what is mounted on it.
mkdir -p /tmp/root && mount --bind / /tmp/root
truncate -s 14G "$shots/disk"
# With this file, systemd believes that it is in a container: no security of the
# kernel, and no way to power off.
rm -f /tmp/root/.dockerenv
mke2fs -q -t ext4 -d /tmp/root "$shots/disk" || exit 1
umount /tmp/root
echo "::endgroup::"

timeout 420 qemu-system-x86_64 -enable-kvm -cpu host -smp 2 -m 2048 -display none -no-reboot -serial stdio -monitor none -nic none \
    -kernel "$shots/kernel" -initrd "$shots/initrd" -append "root=/dev/vda rw console=ttyS0 loglevel=4 systemd.show_status=0 systemd.firstboot=no" \
    -drive "file=$shots/disk,format=raw,if=virtio,cache=unsafe" </dev/null | tr -d '\r' | tee "$shots/serial.txt"
rm -f "$shots/disk" "$shots/initrd" "$shots/kernel"
grep -q '^END shield$' "$shots/serial.txt" || { echo "FAIL shield: the machine did not finish"; exit 1; }
! grep -q '^FAIL' "$shots/serial.txt"
