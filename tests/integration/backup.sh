# NEXORA Sauvegarde with a real USB drive that is plugged in and pulled out: QEMU
# plays the drive, the kernel of Arch and udisks do the rest.
#   backup.sh SHOTS
shots="${1:-/tmp/shots}"
source "$(dirname -- "${BASH_SOURCE[0]}")/prepare.sh"
umount /usr/lib/modules 2>/dev/null || true
prepare backup linux mkinitcpio qemu-system-x86 openbsd-netcat restic udisks2 exfatprogs ntfs-3g ntfsprogs python python-gobject at-spi2-core papirus-icon-theme
install -Dm644 "$src/tests/fixtures/notifications.py" /opt/notifications.py
install -Dm644 "$src/tests/fixtures/ui.py" /opt/ui.py
systemctl mask NetworkManager.service >/dev/null 2>&1
# udisks only opens a drive for somebody who sits in front of the PC.
mkdir -p /etc/systemd/system/getty@tty1.service.d
printf '[Service]\nExecStart=\nExecStart=-/usr/bin/agetty --autologin sam --noclear %%I linux\n' >/etc/systemd/system/getty@tty1.service.d/sam.conf

truncate -s 1200M /tmp/elements.img && mkfs.exfat -L ELEMENTS /tmp/elements.img >/dev/null || exit 1
truncate -s 1200M /tmp/windows.img && mkfs.ntfs -F -Q -q -L "Mes photos" /tmp/windows.img >/dev/null || exit 1
# The hand that plugs a drive in and pulls it out, when the machine asks for it.
(
    done=0
    while sleep 0.3; do
        mapfile -t asked < <(tr -d '\r' <"$shots/serial.txt" 2>/dev/null | grep -aE '^(PLUG|PULL) [a-z]+$')
        for ((; done < ${#asked[@]}; done++)); do
            read -r what drive <<<"${asked[done]}"
            if [[ "$what" == PLUG ]]; then echo "device_add usb-storage,id=plugged-$drive,drive=$drive,bus=usb.0"; else echo "device_del plugged-$drive"; fi | nc -NU /tmp/monitor >/dev/null
        done
    done
) & hand=$!
source "$src/tests/integration/machine.sh"
machine backup "$src/tests/integration/backup_probe.sh" 420 -device qemu-xhci,id=usb -chardev socket,id=hand,path=/tmp/monitor,server=on,wait=off -mon chardev=hand,mode=readline \
    -blockdev driver=raw,node-name=elements,file.driver=file,file.filename=/tmp/elements.img,cache.no-flush=on \
    -blockdev driver=raw,node-name=windows,file.driver=file,file.filename=/tmp/windows.img,cache.no-flush=on
code=$?
kill $hand
exit $code
