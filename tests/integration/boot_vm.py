#!/usr/bin/env python3
"""Boots a disk or an ISO in QEMU, types the passwords and checks the result.

    boot_vm.py DISK SHOTS EDITION ENCRYPT FIRMWARE      installed system
    boot_vm.py --iso ISO SHOTS EDITION FIRMWARE         live system

Used by boot_vm.sh and the ISO build. Pictures of the screen go to SHOTS.
"""
import base64
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
iso = sys.argv[1] == "--iso"
if iso:
    image, shots, edition, firmware = sys.argv[2:6]
    encrypt = False
else:
    image, shots, edition, encrypt, firmware = sys.argv[1:6]
    encrypt = encrypt == "1"
shots = Path(shots)
work = shots / "work"
work.mkdir(parents=True, exist_ok=True)
MEMORY = {"lite": 2048, "standard": 4096, "full": 6144}[edition]
GREEN = (53, 168, 84)
failed = False


def check(name, good, detail=""):
    global failed
    print(("ok   " if good else "FAIL ") + f"boot: {name}" + (f" ({detail})" if detail and not good else ""), flush=True)
    failed = failed or not good


class Machine:
    def __init__(self, name, extra=(), measure=False, script="boot_probe.sh"):
        self.name = name
        self.serial = work / f"{name}.serial"
        self.count = 0
        probe = (HERE / script).read_text().replace("@MEASURE@", "1" if measure else "0")
        # Plasma only runs here: the XFCE editions try their settings in a container.
        settings = base64.b64encode((HERE / "settings.sh").read_bytes()).decode() if edition == "full" and not iso else ""
        probe = probe.replace("@SETTINGS@", settings)
        code = base64.b64encode(probe.encode()).decode()
        unit = ("[Unit]\nDescription=Boot test\nAfter=basic.target\n[Service]\nType=exec\n"
                f"ExecStart=/bin/bash -c \"echo {code} | base64 -d >/run/probe; exec bash /run/probe\"\n")
        # systemd takes these from the virtual hardware: the disk that we test is not
        # modified, it is the one people would get.
        credentials = {
            "systemd.extra-unit.nexora-probe.service": unit,
            "systemd.unit-dropin.multi-user.target": "[Unit]\nWants=nexora-probe.service\n",
        }
        credentials.update(extra)
        command = ["qemu-system-x86_64", "-enable-kvm", "-cpu", "host", "-smp", "2", "-m", str(MEMORY), "-machine", "q35",
                   "-display", "none", "-device", "virtio-vga,xres=1280,yres=800", "-serial", f"file:{self.serial}",
                   "-nic", "user,id=net0,model=virtio-net-pci,mac=52:54:00:12:34:56",
                   "-object", f"filter-dump,id=dump0,netdev=net0,file={work}/{name}.pcap", "-qmp", f"unix:{work}/{name}.qmp,server=on,wait=off"]
        if iso:
            # As people do it: the ISO copied on a USB stick.
            command += ["-drive", f"if=none,id=stick,format=raw,readonly=on,file={image}", "-device", "qemu-xhci",
                        "-device", "usb-storage,drive=stick,bootindex=0"]
        else:
            command += ["-drive", f"file={image},format=raw,if=virtio,cache=unsafe,snapshot=on", "-device", "qemu-xhci,id=usb"]
        if firmware == "uefi":
            shutil.copy("/usr/share/edk2/x64/OVMF_VARS.4m.fd", work / f"{name}.vars")
            command += ["-drive", "if=pflash,format=raw,readonly=on,file=/usr/share/edk2/x64/OVMF_CODE.4m.fd",
                        "-drive", f"if=pflash,format=raw,file={work}/{name}.vars"]
        if not iso and (work / "battery.aml").exists():
            command += ["-acpitable", f"file={work}/battery.aml"]
        for number, (key, value) in enumerate(credentials.items()):
            file = work / f"{name}.credential{number}"
            file.write_text(f"io.systemd.credential.binary:{key}=" + base64.b64encode(value.encode()).decode())
            command += ["-smbios", f"type=11,path={file}"]
        self.process = subprocess.Popen(command)
        for _ in range(50):
            try:
                self.socket = socket.socket(socket.AF_UNIX)
                self.socket.connect(f"{work}/{name}.qmp")
                break
            except OSError:
                time.sleep(0.2)
        self.stream = self.socket.makefile("rw")
        self.stream.readline()
        self.send("qmp_capabilities")

    def send(self, command, **arguments):
        self.stream.write(json.dumps({"execute": command, "arguments": arguments}) + "\n")
        self.stream.flush()
        while True:
            answer = json.loads(self.stream.readline())
            if "return" in answer or "error" in answer:
                return answer

    def picture(self, label=None):
        """Returns (width, height, pixels); keeps a PNG when it has a label."""
        file = work / f"{self.name}.ppm"
        self.send("screendump", filename=str(file))
        if label:
            self.count += 1
            self.send("screendump", filename=str(shots / f"{self.name}-{self.count:02d}-{label}.png"), format="png")
        _, size, _, pixels = file.read_bytes().split(b"\n", 3)
        width, height = map(int, size.split())
        return width, height, pixels

    def log(self):
        return self.serial.read_text(errors="replace") if self.serial.exists() else ""

    def wait_for(self, text, seconds):
        end = time.time() + seconds
        while time.time() < end and self.process.poll() is None:
            if text in self.log():
                return True
            time.sleep(1)
        return text in self.log()

    def type(self, text):
        """Presses the keys a person presses on a French AZERTY keyboard."""
        moved = {"a": "q", "q": "a", "z": "w", "w": "z", "m": "semicolon", " ": "spc"}
        for letter in text:
            keys = ["shift", letter] if letter.isdigit() else [moved.get(letter, letter)]
            self.press(*keys)

    def press(self, *keys):
        self.send("send-key", keys=[{"type": "qcode", "data": key} for key in keys])
        time.sleep(0.15)


def share(picture, colour):
    """How much of the screen has this colour, or almost."""
    width, height, pixels = picture
    points = range(0, width * height * 3, 3 * 37)
    return sum(all(abs(pixels[at + c] - colour[c]) < 30 for c in range(3)) for at in points) / len(points)


def longest_green_line(picture):
    """Width of the longest horizontal line in the green of the password box."""
    width, height, pixels = picture
    best = 0
    for y in range(height // 3, height):
        row = pixels[y * width * 3:(y + 1) * width * 3]
        run = 0
        for x in range(0, len(row), 3):
            if all(abs(row[x + c] - GREEN[c]) < 24 for c in range(3)):
                run += 1
                best = max(best, run)
            else:
                run = 0
    return best


def shows_logo(picture):
    """The boot screen: its plain background around, white and green inside."""
    width, height, pixels = picture
    corner = pixels[:3]
    if any(abs(corner[c] - (0x1E, 0x24, 0x20)[c]) > 6 for c in range(3)):
        return False
    middle = pixels[(int(height * .36) * width + width // 2 - 60) * 3:(int(height * .36) * width + width // 2 + 60) * 3]
    colors = [middle[i:i + 3] for i in range(0, len(middle), 3)]
    return any(min(c) > 240 for c in colors) and any(c[1] > c[0] + 40 and c[1] > c[2] + 40 for c in colors)


# Looks at the screen until the login window is there. On an encrypted disk, the
# password is typed when the green box shows up, as a person would do.
def boot(name, extra=(), measure=False, keep=True, script="boot_probe.sh"):
    machine = Machine(name, extra, measure, script)
    splash = asked = False
    end = time.time() + 150
    last = None
    while time.time() < end and "PROBE login-screen" not in machine.log() and machine.process.poll() is None:
        picture = machine.picture()
        if not splash and shows_logo(picture):
            splash = True
            machine.picture("boot-screen")
        if encrypt and not asked and longest_green_line(picture) > 200:
            time.sleep(1)
            machine.picture("disk-password")
            machine.type("waza qm1")
            machine.picture("disk-password-typed")
            machine.press("ret")
            asked = True
        elif keep and time.time() - (last or 0) > 6:
            last = time.time()
            machine.picture("start")
        time.sleep(0.4)
    return machine, splash, asked


def usb_story(machine):
    """Plugs a stick and a keyboard in the running PC, when the probe asks for it."""
    stick = work / "stick.img"
    stick.write_bytes(b"NEXORA".ljust(64 << 20, b"\0"))

    def plug():
        answer = machine.send("device_add", driver="usb-storage", id="stick", bus="usb.0", drive="stickdata", serial="NX-0001")
        check("USB: the test can plug a stick", "return" in answer, str(answer))

    if not machine.wait_for("PROBE usb-plug", 120):
        return
    machine.send("blockdev-add", **{"node-name": "stickdata", "driver": "raw", "file": {"driver": "file", "filename": str(stick)}})
    machine.send("device_add", driver="usb-kbd", id="keys", bus="usb.0")
    plug()
    machine.wait_for("PROBE usb-blocked", 60)
    machine.picture("usb-alert")
    machine.wait_for("PROBE usb-unplug", 60)
    machine.send("device_del", id="stick")
    machine.wait_for("PROBE usb-again", 60)
    plug()
    machine.wait_for("PROBE alerts-done", 210)
    machine.picture("alerts")


def check_usb(log):
    print("\n".join(line for line in log.splitlines() if line.startswith(("PROBE usb", "PROBE alerts"))))
    for name, key, wanted in (
            ("an unknown stick is blocked", "usb-blocked", "stick=1 disks=0"), ("a keyboard still works", "usb-keyboard", "1"),
            ("an allowed stick can be read", "usb-allowed", "disks=1 read=NEXORA"), ("it is still allowed when it comes back", "usb-back", "disks=1"),
            ("a stick in use is not cut", "usb-in-use", "disks=1 files=1"), ("a forgotten stick is blocked", "usb-forgotten", "disks=0"),
            ("turned off, everything comes back", "usb-off", "disks=1")):
        check(f"USB: {name}", value(log, key) == wanted, value(log, key))
    for name, key, wanted in (
            ("the program runs in the session, once", "alerts-running", "1"), ("a blocked stick", "alerts-usb", "1"), ("locked account", "alerts-locked", "1"),
            ("firewall off", "alerts-firewall", "1"), ("a restart of the firewall is not an alert", "alerts-restart", "1"), ("new account", "alerts-account", "1"),
            ("a VPN that stops alone, and where the traffic goes", "alerts-vpn", "1 1"), ("a VPN stopped on purpose is not an alert", "alerts-vpn-asked", "1"),
            ("the VPN says since when it is up", "vpn-clock", "1"),
            ("turned off, nothing is shown", "alerts-silent", "0"), ("the history has them all", "alerts-history", "1 1 1 2"), ("without the right to read: says so", "alerts-other", "4")):
        check(f"alerts: {name}", value(log, key) == wanted, value(log, key))


def finish(machine, seconds):
    try:
        machine.process.wait(seconds)
        return True
    except subprocess.TimeoutExpired:
        machine.picture("stuck")
        machine.process.kill()
        return False


def lines(log, key):
    return [line[6 + len(key):].strip() for line in log.splitlines() if line.startswith(f"PROBE {key}")]


def value(log, key):
    found = lines(log, key)
    return found[0] if found else ""


def common(machine, splash):
    log = machine.log()
    check("the boot screen appears", splash)
    check("the login screen starts", value(log, "login-screen") == "active", value(log, "login-screen") or "never")
    check("no service failed", "PROBE failed" in log and value(log, "failed ") == "" and not value(log, "failed"), value(log, "failed"))
    check("no services wait for each other", value(log, "cycles") == "0", value(log, "cycles"))
    check("the native tool changes the power profile", value(log, "power-saver") == "power-saver" and value(log, "balanced") == "balanced",
          value(log, "power-saver") + "/" + value(log, "balanced"))
    check("the automatic power profile works", value(log, "auto-performance") == "success 0", value(log, "auto-performance"))
    check("one compression of the memory, not two", value(log, "zswap") == "N", value(log, "zswap"))
    check("the compressed swap is on", "zram0" in value(log, "swap"), value(log, "swap"))


def session(machine, automatic=False):
    machine.wait_for("PROBE ready-for-login", 60)
    if not automatic:
        machine.picture("login")
        machine.type("azerty1")
        machine.picture("login-typed")
        machine.press("ret")
    machine.wait_for("PROBE look-now", 200)
    machine.picture("desktop")


def sent(capture, start):
    """What the PC itself sent after the lock, except what is needed to join a network and the VPN server."""
    data = capture.read_bytes()
    # A capture file starts with 24 bytes, then 16 bytes before each packet.
    position, leaks, vpn, total = 24, [], 0, 0
    while position + 16 <= len(data):
        size = struct.unpack_from("<I", data, position + 8)[0]
        packet, here = data[position + 16:position + 16 + size], position
        position += 16 + size
        # Only what our PC sends, not what it receives.
        if here < start or packet[6:12] != bytes.fromhex("525400123456"):
            continue
        total += 1
        kind = struct.unpack_from("!H", packet, 12)[0]
        if kind == 0x0806:
            continue
        if kind == 0x0800:
            protocol, target, after = packet[23], ".".join(map(str, packet[30:34])), 14 + (packet[14] & 15) * 4
        elif kind == 0x86DD:
            protocol, target, after = packet[20], packet[38:54].hex(":", 2), 54
            if protocol == 0:
                protocol, after = packet[54], 54 + (packet[55] + 1) * 8
        else:
            leaks.append(f"type {kind:04x}")
            continue
        port = struct.unpack_from("!H", packet, after + 2)[0] if protocol in (6, 17) else 0
        if (protocol, target, port) == (17, "203.0.113.9", 51820):
            vpn += 1
        elif not (protocol == 17 and port in (67, 547) or protocol == 58 and packet[after] in (133, 135, 136, 143)):
            leaks.append(f"protocol {protocol} to {target} port {port}")
    return leaks, vpn, total


def test_lock():
    machine = Machine("lock", script="boot_lock.sh")
    if machine.wait_for("PROBE locked", 240):
        lock["start"] = (work / "lock.pcap").stat().st_size
    machine.wait_for("PROBE lock-after-reboot", 300)
    time.sleep(15)
    lock["end"] = (work / "lock.pcap").stat().st_size
    lock["off"] = finish(machine, 120)
    lock["log"] = machine.log()


def check_lock():
    log = lock.get("log", "")
    print("\n".join(line for line in log.splitlines() if line.startswith(("PROBE lock", "PROBE armor", "PROBE security"))))
    closed = "page=0 name=0 ping=0"
    check("VPN lock: Internet works before", "page=1 name=1" in value(log, "lock-before"), value(log, "lock-before"))
    check("VPN lock: turned on", value(log, "lock-on") == "0", value(log, "lock-on"))
    check("VPN lock: Internet is closed", value(log, "lock-same-boot") == closed, value(log, "lock-same-boot"))
    check("VPN lock: loaded after a real restart", value(log, "lock-unit") == "active network active", value(log, "lock-unit"))
    check("VPN lock: Internet is still closed", value(log, "lock-after-reboot") == closed, value(log, "lock-after-reboot"))
    if "start" in lock:
        capture = work / "lock.pcap"
        whole = capture.read_bytes()
        (work / "locked.pcap").write_bytes(whole[:lock["end"]])
        leaks, vpn, total = sent(work / "locked.pcap", lock["start"])
        before, _, _ = sent(capture, 0)
        check("VPN lock: the capture sees ordinary traffic", len(before) > len(leaks), str(len(before)))
        check("VPN lock: nothing left the PC during the restart", total > 0 and not leaks, f"{total} packets, " + ", ".join(sorted(set(leaks))[:8]))
        check("VPN lock: the automatic VPN calls its server", vpn > 0, str(vpn))
    states = {parts[0]: parts[1:] for parts in (line.split("\t") for line in lines(log, "security")) if len(parts) > 3}
    for name in ("firewall", "updates", "packages", "accounts", "services", "logins"):
        check(f"security on a new system: {name}", states.get(name, [""])[0] == "good", " ".join(states.get(name, ["no answer"])))
    check("AppArmor: turned on", value(log, "armor-on") == "0", value(log, "armor-on"))
    check("AppArmor: active after a restart", value(log, "armor ").startswith("Y"), value(log, "armor "))
    check("AppArmor: seen by the security tool", value(log, "armor-status") == "good", value(log, "armor-status"))
    check("AppArmor: no service fails", "PROBE armor-failed" in log and not value(log, "armor-failed"), value(log, "armor-failed"))
    check("AppArmor: the login screen starts", value(log, "armor-screen") == "active", value(log, "armor-screen"))
    check("AppArmor: a refusal is one alert", value(log, "armor-alert") == "1", value(log, "armor-alert"))
    check("VPN lock: turned off", value(log, "lock-off") == "0" and lock.get("off"), value(log, "lock-off"))


def test_battery(log):
    check("battery: seen by Linux", value(log, "battery ") == "57 Charging", value(log, "battery "))
    check("battery: seen by the desktop", value(log, "battery-desktop") == "57%", value(log, "battery-desktop"))
    check("battery: seen by NEXORA", "57" in value(log, "battery-nexora"), value(log, "battery-nexora"))
    check("battery: the desktop writes the percentage", value(log, "battery-label") in ("1", "true"), value(log, "battery-label"))


def choose_fallback():
    """Asks GRUB for the long-term kernel at the next start, like its menu does."""
    disk = subprocess.run(["losetup", "-fP", "--show", image], check=True, capture_output=True, text=True).stdout.strip()
    folder = work / "boot"
    folder.mkdir(exist_ok=True)
    try:
        subprocess.run(["mount", f"{disk}p2", folder], check=True)
        menu = (folder / "grub/grub.cfg").read_text()
        entry = re.search(r"'(gnulinux-linux-lts-advanced-[^']+)'", menu)
        above = re.search(r"^submenu .*'(gnulinux-advanced-[^']+)'", menu, re.M)
        check("the menu has the fallback kernel", entry)
        if entry:
            wanted = (above[1] + ">" if above else "") + entry[1]
            text = f"# GRUB Environment Block\nnext_entry={wanted}\n"
            (folder / "grub/grubenv").write_text(text.ljust(1024, "#"))
        return bool(entry)
    finally:
        subprocess.run(["umount", folder])
        subprocess.run(["losetup", "-d", disk])


lock = {}
machine, splash, asked = boot("first", measure=not iso and edition == "lite" and not encrypt)
machine.wait_for("PROBE ready-for-login", 60)
common(machine, splash)
if encrypt:
    check("the disk password is asked on the boot screen", asked)
if iso:
    machine.wait_for("PROBE ready-for-login", 60)
    machine.wait_for("PROBE look-now", 200)
    machine.picture("desktop")
    check("the live desktop opens by itself", value(machine.log(), "desktop") not in ("", "0"), value(machine.log(), "desktop"))
else:
    session(machine)
    check("the AZERTY password opens the desktop", value(machine.log(), "desktop") not in ("", "0"), value(machine.log(), "desktop"))
painted, photographed = 0, 1
if not iso:
    usb_story(machine)
    if edition == "full":
        for picture in ("settings-window", "settings-mac"):
            if machine.wait_for(f"PROBE {picture}", 400):
                machine.picture(picture)
        machine.wait_for("PROBE settings-done", 120)
    if machine.wait_for("PROBE login-look-color", 240):
        painted = share(machine.picture("login-color"), (0xC0, 0x30, 0x80))
    if machine.wait_for("PROBE login-look-picture", 90):
        photographed = share(machine.picture("login-picture"), (0xC0, 0x30, 0x80))
    machine.wait_for("PROBE login-done", 60)
done = finish(machine, 900 if edition == "lite" else 240)
check("the PC powers off", done)
print(machine.log())
if not iso:
    check("security: read without a password", value(machine.log(), "security-read") == "10", value(machine.log(), "security-read"))
    check("security: no change without a password", value(machine.log(), "security-write") == "active", value(machine.log(), "security-write"))
    check_usb(machine.log())
    test_battery(machine.log())
    check("the main kernel is the default", "lts" not in value(machine.log(), "kernel "), value(machine.log(), "kernel "))
    log = machine.log()
    check("login screen: no change without a password", value(log, "login-refused") in ("1 same", "124 same"), value(log, "login-refused"))
    check("login screen: colour from the settings", value(log, "login-color") == "0 #c03080", value(log, "login-color"))
    check("login screen: text size", value(log, "login-size") == "0 14", value(log, "login-size"))
    check("login screen: the colour is on the screen", painted > 0.4, f"{painted:.0%}")
    check("login screen: a picture, readable by the login screen", value(log, "login-picture") == "0 644 root same", value(log, "login-picture"))
    check("login screen: the colour is gone", photographed < 0.05, f"{photographed:.0%}")
    check("login screen: a file that is not a picture is refused", value(log, "login-secret") == "2" and value(log, "login-bad") == "2")
    check("login screen: back to the NEXORA one", value(log, "login-reset") == "0 same active", value(log, "login-reset"))
    if edition == "full":
        check("settings: every Plasma setting", value(machine.log(), "settings-code") == "0", value(machine.log(), "settings-code"))
        check("settings: the bar really moves", value(machine.log(), "settings-bar") == "top bottom", value(machine.log(), "settings-bar"))
        check("settings: whole style", value(machine.log(), "settings-style") == "0 0 plasma=1", value(machine.log(), "settings-style"))

if not iso and not encrypt:
    # Same system, with huge pages only for the programs that ask for them.
    advice = "w /sys/kernel/mm/transparent_hugepage/enabled - - - - madvise\n"
    beside = threading.Thread(target=test_lock)
    beside.start()
    second, _, _ = boot("second", {"tmpfiles.extra": advice}, keep=False)
    session(second)
    finish(second, 240)
    print(f"HUGEPAGES always: {value(machine.log(), 'memory-used')} | madvise: {value(second.log(), 'memory-used')} "
          f"[{value(second.log(), 'hugepages')}]")
    beside.join()
    check_lock()
if not iso and edition != "lite" and choose_fallback():
    fallback, _, _ = boot("fallback", keep=False, script="boot_fallback.sh")
    fallback.wait_for("PROBE login-screen", 60)
    fallback.picture("login")
    check("fallback kernel: the PC powers off", finish(fallback, 90))
    log = fallback.log()
    print("\n".join(line for line in log.splitlines() if line.startswith("PROBE fallback")))
    check("fallback kernel: it is the one running", value(log, "fallback-kernel").endswith("lts"), value(log, "fallback-kernel"))
    check("fallback kernel: the login screen starts", value(log, "login-screen") == "active", value(log, "login-screen"))
    check("fallback kernel: no service failed", "PROBE fallback-failed" in log and not value(log, "fallback-failed"), value(log, "fallback-failed"))
    check("fallback kernel: the network works", value(log, "fallback-network").startswith("connected"), value(log, "fallback-network"))
for file in work.glob("*.ppm"):
    os.remove(file)
sys.exit(failed)
