# The Bluetooth window, with the real service and the real kernel of Arch. The
# mouse, the keyboard and the sensor around only exist inside the machine.
#   bluetooth.sh SHOTS
shots="${1:-/tmp/shots}"
source "$(dirname -- "${BASH_SOURCE[0]}")/prepare.sh"
umount /usr/lib/modules 2>/dev/null || true
prepare bluetooth linux mkinitcpio qemu-system-x86 bluez bluez-utils python python-pip python-gobject at-spi2-core papirus-icon-theme
python -m venv /opt/bumble && /opt/bumble/bin/pip install -q bumble || exit 1
install -Dm644 "$src/tests/fixtures/bluetooth_devices.py" /opt/bumble/devices.py
install -Dm644 "$src/tests/fixtures/ui.py" /opt/ui.py
install -Dm644 "$src/profile/layers/xfce/airootfs/usr/share/applications/nexora-bluetooth.desktop" /usr/share/applications/nexora-bluetooth.desktop
systemctl enable bluetooth.service >/dev/null 2>&1
systemctl mask NetworkManager.service >/dev/null 2>&1
source "$src/tests/integration/machine.sh"
machine bluetooth "$src/tests/integration/bluetooth_probe.sh" 300
