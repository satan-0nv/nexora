# Sourced by the tests that need the kernel of Arch itself, and not the one of the
# computer that runs the test: this container becomes the disk of a small virtual
# machine, which plays a script as root and says what happened on its serial line.
#   machine NAME SCRIPT SECONDS [QEMU OPTION...]
# The script ends with the line "END NAME".
machine() {
    local name="$1" script="$2" seconds="$3" version; shift 3
    echo "::group::Machine"
    version="$(ls /usr/lib/modules | sort -V | tail -n 1)"
    echo 'MODULES=(virtio_pci virtio_blk ext4)
HOOKS=(base udev modconf block filesystems)' >/tmp/mkinitcpio.conf
    mkinitcpio -c /tmp/mkinitcpio.conf -k "$version" -g "$shots/initrd" >/dev/null || true
    cp "/usr/lib/modules/$version/vmlinuz" "$shots/kernel"
    install -m755 "$script" /usr/local/bin/machine-probe
    cat >/etc/systemd/system/machine-probe.service <<'UNIT'
[Unit]
After=multi-user.target
[Service]
Type=oneshot
StandardOutput=tty
StandardError=tty
TTYPath=/dev/ttyS0
Environment=LANG=C.UTF-8 HOME=/root
ExecStart=/bin/bash /usr/local/bin/machine-probe
ExecStopPost=/usr/bin/systemctl poweroff --force
UNIT
    mkdir -p /etc/systemd/system/graphical.target.wants
    ln -sf /etc/systemd/system/machine-probe.service /etc/systemd/system/graphical.target.wants/
    # The first start of a new Arch asks for the time zone, and nobody is there. The
    # login screen would take the console away from the test.
    systemctl mask systemd-firstboot.service serial-getty@ttyS0.service systemd-networkd-wait-online.service >/dev/null 2>&1
    # The disk of the machine is this container, without what is mounted on it.
    mkdir -p /tmp/root && mount --bind / /tmp/root
    truncate -s 14G "$shots/disk"
    # With this file, systemd believes that it is in a container: no security of the
    # kernel, and no way to power off.
    rm -f /tmp/root/.dockerenv
    mke2fs -q -t ext4 -d /tmp/root "$shots/disk" || exit 1
    umount /tmp/root
    echo "::endgroup::"

    timeout "$seconds" qemu-system-x86_64 -enable-kvm -cpu host -smp 2 -m 2048 -display none -no-reboot -serial stdio -monitor none -nic none "$@" \
        -kernel "$shots/kernel" -initrd "$shots/initrd" -append "root=/dev/vda rw console=ttyS0 loglevel=4 systemd.show_status=0 systemd.firstboot=no" \
        -drive "file=$shots/disk,format=raw,if=virtio,cache=unsafe" </dev/null | sed -u 's/\r//g' | tee "$shots/serial.txt"
    # The pictures that the script took are inside that disk.
    mkdir -p /tmp/root && mount -o loop,ro "$shots/disk" /tmp/root && { cp /tmp/root/var/shots/* "$shots/" 2>/dev/null; umount /tmp/root; }
    rm -f "$shots/disk" "$shots/initrd" "$shots/kernel"
    grep -q "^END $name\$" "$shots/serial.txt" || { echo "FAIL $name: the machine did not finish"; return 1; }
    ! grep -q '^FAIL' "$shots/serial.txt"
}
