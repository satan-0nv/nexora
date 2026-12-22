#!/usr/bin/env bash
# Installs the base system on a virtual disk with the real install-disk: real
# partitions, file systems, encryption, packages and boot loader. The desktop
# part is replaced by a stub; install_target.sh tests it.
#   install_disk.sh ENCRYPT       run as root in a disposable Arch container
#                                 with /dev and the IPC namespace of the host
set -euo pipefail

encrypt="$1"
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
failed=0
check() { if eval "$2"; then printf 'ok   %s\n' "$1"; else printf 'FAIL %s\n' "$1" >&2; failed=1; fi; }

sed -i '/^NoExtract/d' /etc/pacman.conf
pacman -Syu --noconfirm --needed arch-install-scripts cryptsetup dosfstools e2fsprogs gptfdisk perl lvm2 >/dev/null
work="$(mktemp -d)"
mkdir -p "$work/lib" "$work/look" /mnt
cp "$src/profile/airootfs/usr/local/lib/nexora/install-disk" "$work/lib/"
printf '#!/usr/bin/env bash\necho "desktop $*"\n[[ ! -e "%s/no-network" ]]\n' "$work" >"$work/lib/apply-target"
chmod +x "$work/lib/"*
export NEXORA_TEST=1 NEXORA_ETC=/etc NEXORA_LANGUAGE_TOOL="$src/profile/airootfs/usr/local/bin/nexora-language"
tool="$work/lib/install-disk"

truncate -s 30G "$work/disk.img"; truncate -s 5G "$work/small.img"
disk="$(losetup -fP --show "$work/disk.img")"; small="$(losetup -f --show "$work/small.img")"
cleanup() {
    umount -R /mnt 2>/dev/null || true
    umount "$work/look" 2>/dev/null || true
    cryptsetup close nexora-root 2>/dev/null || true
    losetup -d "$disk" "$small" 2>/dev/null || true
}
trap cleanup EXIT

config() {
    printf '%s\n' "DISK=$disk" "DISK_ID=$("$tool" --list | awk -F'\t' -v d="$disk" '$1 == d { print $5 }')" "ENCRYPT=$encrypt" HOSTNAME=mon-pc USERNAME=sam LANGUAGE=fr KEYBOARD=fr TIMEZONE=Europe/Paris EDITION=lite NVIDIA=0 >"$work/config"
    local pair; for pair in "$@"; do sed -i "s|^${pair%%=*}=.*|$pair|" "$work/config"; done
}
refused() { config "$@"; ! "$tool" --check "$work/config" 2>/dev/null; }

echo "::group::Refusals"
config; check 'disk: good answers are accepted' '"$tool" --check "$work/config"'
check 'disk: the list shows it' '"$tool" --list | grep "^$disk" >/dev/null'
check 'disk: too small' 'refused DISK=$small && ! "$tool" --list | grep "^$small" >/dev/null'
check 'disk: not a disk' 'refused DISK=/dev/null && refused DISK=/dev/nothere && refused "DISK=/dev/../etc/passwd"'
check 'disk: system accounts and bad names' 'refused USERNAME=root && refused USERNAME=lightdm && refused USERNAME=storage && refused "USERNAME=a b" && refused "HOSTNAME=-x"'
check 'disk: another disk with the same name' 'refused DISK_ID=0123456789abcdef && refused DISK_ID='
check 'disk: unknown choices' 'refused TIMEZONE=../../etc/passwd && refused KEYBOARD=xx && refused EDITION=other && refused ENCRYPT=2'
config; echo 'EVIL=$(touch /tmp/evil)' >>"$work/config"
check 'disk: the configuration is never executed' '! "$tool" --check "$work/config" 2>/dev/null && [[ ! -e /tmp/evil ]]'
mkfs.ext4 -qF "$disk"; mount "$disk" "$work/look"; echo precious >"$work/look/file"; sync
config; check 'disk: refused while it is in use' '! printf "secret1\npass word1\n" | "$tool" "$work/config" >/dev/null 2>&1 && [[ "$(cat "$work/look/file")" == precious ]]'
umount "$work/look"
config
check 'disk: refused without a password' '! printf "\n\n" | "$tool" "$work/config" >/dev/null 2>&1 && blkid -s TYPE -o value -p "$disk" | grep -x ext4 >/dev/null'
echo "::endgroup::"

echo "::group::Installation"
touch "$work/no-network"
sed -i 's/^\(.*\)sleep 10$/\1sleep 1/' "$tool"
code=0; printf 'secret|1:x\npass word1\n' | "$tool" "$work/config" >"$work/log" 2>&1 || code=$?
tail -n 25 "$work/log"
echo "::endgroup::"
check 'disk: a network failure in the desktop part can be continued' '(( code == 3 )) && mountpoint -q /mnt'
check 'disk: only one installation at a time' '! flock /run/nexora-install.lock "$tool" --desktop "$work/config" >/dev/null 2>&1 && mountpoint -q /mnt'
rm -f "$work/no-network"
code=0; "$tool" --desktop "$work/config" >>"$work/log" 2>&1 || code=$?
tail -n 6 "$work/log"
check 'disk: the installation ends well' '(( code == 0 )) && grep -q "^@@ 100 " "$work/log" && grep -q "^desktop /mnt lite" "$work/log"'
check 'disk: everything is closed at the end' '! mountpoint -q /mnt && [[ ! -e /dev/mapper/nexora-root ]]'
check 'disk: no password in the log' '! grep -qE "secret\|1|pass word1" "$work/log"'

boot="${disk}p2" system="${disk}p3"
check 'disk: three partitions of the right types' '[[ "$(sfdisk --dump "$disk" | grep -cE "type=(21686148|C12A7328|4F68BCE3)")" == 3 ]]'
check 'disk: BIOS boot code' 'head -c 512 "$disk" | grep -a GRUB >/dev/null'
check 'disk: clean boot partition' 'fsck.fat -n "$boot" >/dev/null'
if (( encrypt )); then
    check 'disk: encrypted with LUKS 2' 'cryptsetup isLuks --type luks2 "$system"'
    check 'disk: free blocks reach the SSD' 'cryptsetup luksDump "$system" | grep -q "allow-discards"'
    check 'disk: a wrong password is refused' '! printf "pass word2" | cryptsetup open --test-passphrase --key-file=- "$system" 2>/dev/null'
    # Typed at the boot screen: without a key file.
    check 'disk: the typed password opens it' 'printf "pass word1\n" | cryptsetup open "$system" nexora-root'
    root=/dev/mapper/nexora-root
else
    root="$system"
fi
check 'disk: clean system partition' 'fsck.ext4 -fn "$root" >/dev/null 2>&1'
mount "$root" /mnt; mount "$boot" /mnt/boot
uuid="$(blkid -s UUID -o value "$system")"
check 'disk: UEFI fallback loader' '[[ -s /mnt/boot/EFI/BOOT/BOOTX64.EFI ]]'
check 'disk: kernel, boot image and menu' '[[ -s /mnt/boot/vmlinuz-linux && -s /mnt/boot/initramfs-linux.img ]] && grep -q "vmlinuz-linux" /mnt/boot/grub/grub.cfg'
if (( encrypt )); then
    check 'disk: the menu opens the encrypted disk' 'grep -q "rd.luks.name=$uuid=nexora-root root=/dev/mapper/nexora-root" /mnt/boot/grub/grub.cfg'
else
    check 'disk: the menu names the system partition' 'grep -q "root=UUID=$uuid" /mnt/boot/grub/grub.cfg'
fi
arch-chroot /mnt lsinitcpio /boot/initramfs-linux.img >"$work/initramfs"
check 'disk: the boot image can ask for a disk password, in AZERTY' 'grep -q "systemd-cryptsetup$" "$work/initramfs" && grep -q "fr-latin1" "$work/initramfs" && grep -q "etc/vconsole.conf" "$work/initramfs"'
check 'disk: mount table' 'grep -qE "UUID=\S+\s+/\s+ext4" /mnt/etc/fstab && grep -qE "UUID=\S+\s+/boot\s+vfat\s+\S*(fmask=0077|umask=0077)" /mnt/etc/fstab && [[ "$(grep -c "^UUID" /mnt/etc/fstab)" == 2 ]]'
check 'disk: language, keyboard, zone and name' 'grep -qx LANG=fr_FR.UTF-8 /mnt/etc/locale.conf && grep -qx KEYMAP=fr-latin1 /mnt/etc/vconsole.conf && grep -q "\"fr\"" /mnt/etc/X11/xorg.conf.d/00-keyboard.conf && [[ "$(readlink /mnt/etc/localtime)" == */Europe/Paris && "$(cat /mnt/etc/hostname)" == mon-pc ]]'
hash="$(sed -n 's/^sam:\([^:]*\):.*/\1/p' /mnt/etc/shadow)"
check 'disk: the user password works' '[[ -n "$hash" ]] && HASH="$hash" perl -e "exit(crypt(q(secret|1:x), \$ENV{HASH}) eq \$ENV{HASH} ? 0 : 1)"'
check 'disk: administrator account, root locked' 'arch-chroot /mnt id -nG sam | grep -w wheel >/dev/null && grep -qE "^root:[!*]" /mnt/etc/shadow && [[ "$(stat -c %a /mnt/etc/sudoers.d/10-nexora-wheel)" == 440 ]]'
check 'disk: no package file is damaged' '[[ -z "$(arch-chroot /mnt pacman -Qkq 2>/dev/null | head -n 5)" ]]'

umount -R /mnt; ! [[ -e /dev/mapper/nexora-root ]] || cryptsetup close nexora-root
echo "::group::Failures"
# Packages cannot be installed: everything has to be closed again.
config; mkdir "$work/bin"; printf '#!/bin/sh\nexit 1\n' >"$work/bin/pacstrap"; chmod +x "$work/bin/pacstrap"
code=0; printf 'secret|1:x\npass word1\n' | PATH="$work/bin:$PATH" "$tool" "$work/config" >"$work/log" 2>&1 || code=$?
echo "::endgroup::"
check 'disk: a failure closes the disk' '(( code == 1 )) && ! mountpoint -q /mnt && [[ ! -e /dev/mapper/nexora-root && ! -e /run/nexora-install.active ]]'
check 'disk: a new attempt is possible' 'config && "$tool" --check "$work/config"'

(( failed == 0 )) && echo "Disk installation test passed (encrypted: $encrypt)."
exit "$failed"
