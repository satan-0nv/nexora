# A PC with Windows gets NEXORA in its free space, with the real installer. Then it
# lives in a virtual machine: it starts, breaks its system, goes back from the boot
# menu, loses power at the worst moment, and still starts Windows. "Windows" is a
# small program that says its name. The desktop is left out: boot_vm.sh has it.
#   beside.sh SHOTS      run as root in a disposable privileged Arch container with
#                        /dev, /dev/kvm and the IPC namespace of the host
set -uo pipefail
source "$(dirname -- "${BASH_SOURCE[0]}")/prepare.sh"
shots="${1:?pictures}"
prepare beside arch-install-scripts cryptsetup dosfstools e2fsprogs btrfs-progs ntfsprogs gptfdisk grub efibootmgr python \
    qemu-system-x86 qemu-hw-display-virtio-vga qemu-hw-display-virtio-gpu edk2-ovmf
work="$shots/work"
mkdir -p "$work/lib" "$work/look" "$work/bin" /mnt

echo "::group::A PC with Windows"
disk_file="$work/disk.img"
truncate -s 40G "$disk_file"
disk="$(losetup -fP --show "$disk_file")"
cleanup() {
    umount -R /mnt 2>/dev/null || true
    umount "$work/look" 2>/dev/null || true
    [[ -z "$disk" ]] || losetup -d "$disk" 2>/dev/null || true
}
trap cleanup EXIT
# As Windows leaves it once its volume is made smaller: the hole is in the middle.
sfdisk --quiet "$disk" <<'TABLE'
label: gpt
start=2048, size=100MiB, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name="EFI system partition"
size=16MiB, type=E3C9E316-0B5C-4DB8-817D-F92DF00215AE, name="Microsoft reserved partition"
size=4GiB, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7, name="Basic data partition"
start=82655232, size=600MiB, type=DE94BBA4-06D1-4D40-A16A-BFD50179D6AC, attrs="RequiredPartition GUID:63"
TABLE
udevadm settle 2>/dev/null || sleep 2
printf '%s\n' 'serial --unit=0 --speed=115200' 'terminal_output serial console' 'echo "WINDOWS STARTED"' 'sleep 3' 'halt' >"$work/windows.cfg"
grub-mkstandalone -O x86_64-efi -o "$work/windows.efi" --modules="serial echo sleep halt" "boot/grub/grub.cfg=$work/windows.cfg"
mkfs.fat -F 32 -n SYSTEM "${disk}p1" >/dev/null
mount "${disk}p1" "$work/look"
install -Dm644 "$work/windows.efi" "$work/look/EFI/Microsoft/Boot/bootmgfw.efi"
umount "$work/look"
mkfs.ntfs --quick --quiet --label Windows "${disk}p3"
echo "photos of the holidays" >"$work/photos"
ntfscp --quiet "${disk}p3" "$work/photos" photos.txt
echo "::endgroup::"
sums() { local n; for n in 1 2 3 4; do sha256sum <"${disk}p$n"; done; }
table() { sfdisk --dump "$disk"; }

cp "$src/profile/airootfs/usr/local/lib/nexora/install-disk" "$work/lib/"
cat >"$work/lib/apply-target" <<STUB
#!/usr/bin/env bash
set -e
echo "desktop \$*"
[[ ! -e "$work/no-network" ]]
cp /tmp/nexora-apps-*.pkg.tar.zst "\$1/var/cache/nexora-apps.pkg.tar.zst"
arch-chroot "\$1" pacman -U --noconfirm --nodeps --nodeps /var/cache/nexora-apps.pkg.tar.zst
{ echo '#!/usr/bin/env bash'; cat "$src/profile/airootfs/etc/grub.d/42_nexora"; } >"\$1/etc/grub.d/42_nexora"
chmod 755 "\$1/etc/grub.d/42_nexora"
arch-chroot "\$1" systemctl enable NetworkManager.service
arch-chroot "\$1" grub-mkconfig -o /boot/grub/grub.cfg
STUB
chmod +x "$work/lib/"*
sed -i 's/^\(.*\)sleep 10$/\1sleep 1/' "$work/lib/install-disk"
export NEXORA_TEST=1 NEXORA_TEST_UEFI=1 NEXORA_ETC=/etc NEXORA_LANGUAGE_TOOL="$src/profile/airootfs/usr/local/bin/nexora-language"
tool="$work/lib/install-disk"
shown() { "$tool" --list | awk -F'\t' -v d="$disk" -v n="$1" '$1 == d { print $n }'; }
config() {
    printf '%s\n' "DISK=$disk" "DISK_ID=$(shown 5)" MODE=beside FILESYSTEM=btrfs SOFTWARE= ENCRYPT=0 HOSTNAME=mon-pc USERNAME=sam LANGUAGE=fr KEYBOARD=fr \
        TIMEZONE=Europe/Paris EDITION=lite NVIDIA=0 >"$work/config"
}
install_now() { config; code=0; printf 'azerty1\n' | "$tool" "$work/config" >"$work/log" 2>&1 || code=$?; }

echo "::group::Before"
check 'the list has the free space and Windows' '[[ "$(shown 6)" == 35 && "$(shown 7)" == windows ]]'
check 'in BIOS mode: says so, and refuses' 'export NEXORA_TEST_UEFI=0; [[ "$(shown 6)" == bios ]] && config && ! "$tool" --check "$work/config"'
# The first bytes of a volume that BitLocker has locked.
printf '\xeb\x58\x90-FVE-FS-' | dd of="${disk}p4" conv=notrunc status=none
printf '\x00\x00\x01\x00\x00\x00\x00\x00' | dd of="${disk}p4" bs=1 seek=176 conv=notrunc status=none
printf -- '-FVE-FS-\x40\x00\x02\x00' | dd of="${disk}p4" bs=1 seek=65536 conv=notrunc status=none
sync; udevadm settle 2>/dev/null || true
check 'BitLocker is seen' 'blkid -p "${disk}p4"; [[ "$(blkid -p -s TYPE -o value "${disk}p4")" == BitLocker ]]'
dd if=/dev/zero of="${disk}p4" bs=1M count=1 conv=notrunc status=none
echo "recovery" | dd of="${disk}p4" conv=notrunc status=none
sync
sums >"$work/sums"; table >"$work/table"
untouched() { diff "$work/sums" <(sums); }
check 'good answers are accepted' 'config && "$tool" --check "$work/config"'

printf '#!/bin/sh\nexit 1\n' >"$work/bin/pacstrap"; chmod +x "$work/bin/pacstrap"
PATH="$work/bin:$PATH" install_now
check 'a failure gives the space back' 'cat "$work/log"; (( code == 1 )) && diff "$work/table" <(table) && untouched && ! mountpoint -q /mnt && [[ ! -e /run/nexora-install.active ]]'
check 'and says that Windows is fine' 'grep "pas été touchés" "$work/log"'
echo "::endgroup::"

echo "::group::Installation"
touch "$work/no-network"
install_now
tail -n 12 "$work/log"
echo "::endgroup::"
check 'no network for the desktop: can be continued' '(( code == 3 )) && mountpoint -q /mnt'
"$tool" --close >>"$work/log" 2>&1
check 'or given up: the space is free again' 'tail -n 5 "$work/log"; diff "$work/table" <(table) && untouched && ! mountpoint -q /mnt'
rm -f "$work/no-network"
echo "::group::Installation, for good"
install_now
grep -E '^(@@|!!|==>|desktop)' "$work/log"; tail -n 5 "$work/log"
echo "::endgroup::"
check 'the installation ends well' '(( code == 0 )) && grep -q "^@@ 100 " "$work/log"'
check 'Windows did not change, to the last byte' 'untouched && [[ "$(ntfscat "${disk}p3" photos.txt)" == "photos of the holidays" ]]'
check 'its partitions are where they were' '[[ -z "$(comm -23 <(grep ^/dev "$work/table" | sort) <(table | sort))" && "$(table | grep -c ^/dev)" == 6 ]]'
mount -o subvol=/@ "${disk}p6" /mnt && mount "${disk}p5" /mnt/boot
check 'mount table: no copy of the system has its name in it' 'grep -v "^#" /mnt/etc/fstab; grep -qE "\s/\s+btrfs\s" /mnt/etc/fstab && ! grep -E "\s/\s+btrfs\s.*subvol=" /mnt/etc/fstab && ! grep subvolid /mnt/etc/fstab && [[ "$(grep -cE "btrfs.*subvol=/@(home|log|cache)" /mnt/etc/fstab)" == 3 ]]'
check 'the clock is shared with Windows' 'grep -x LOCAL /mnt/etc/adjtime'
check 'the boot menu has Windows' 'grep "nexora-windows-1" /mnt/boot/grub/grub.cfg'
umount -R /mnt
cleanup; disk=''
(( failed == 0 )) || exit 1

python "$src/tests/integration/beside_vm.py" "$disk_file" "$shots" || failed=1
rm -f "$disk_file"
exit "$failed"
