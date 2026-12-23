#!/usr/bin/env python3
"""Boots a disk or an ISO in QEMU, types the passwords and checks the result.

    boot_vm.py DISK SHOTS EDITION ENCRYPT FIRMWARE      installed system
    boot_vm.py --iso ISO SHOTS EDITION FIRMWARE         live system

Used by boot_vm.sh and the ISO build. Pictures of the screen go to SHOTS.
"""
import base64
import json
import os
import shutil
import socket
import subprocess
import sys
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
    def __init__(self, name, extra=(), measure=False):
        self.name = name
        self.serial = work / f"{name}.serial"
        self.count = 0
        probe = (HERE / "boot_probe.sh").read_text().replace("@MEASURE@", "1" if measure else "0")
        code = base64.b64encode(probe.encode()).decode()
        unit = ("[Unit]\nDescription=Boot test\nAfter=basic.target\n[Service]\nType=exec\n"
                f"ExecStart=/bin/bash -c \"echo {code} | base64 -d >/run/probe; exec bash /run/probe\"\n")
        credentials = {
            "systemd.extra-unit.nexora-probe.service": unit,
            "systemd.unit-dropin.multi-user.target": "[Unit]\nWants=nexora-probe.service\n",
        }
        credentials.update(extra)
        command = ["qemu-system-x86_64", "-enable-kvm", "-cpu", "host", "-smp", "2", "-m", str(MEMORY), "-machine", "q35",
                   "-display", "none", "-device", "virtio-vga,xres=1280,yres=800", "-serial", f"file:{self.serial}",
                   "-nic", "user,model=virtio-net-pci", "-qmp", f"unix:{work}/{name}.qmp,server=on,wait=off"]
        if iso:
            # As people do it: the ISO copied on a USB stick.
            command += ["-drive", f"if=none,id=stick,format=raw,readonly=on,file={image}", "-device", "qemu-xhci",
                        "-device", "usb-storage,drive=stick,bootindex=0"]
        else:
            command += ["-drive", f"file={image},format=raw,if=virtio,cache=unsafe,snapshot=on"]
        if firmware == "uefi":
            shutil.copy("/usr/share/edk2/x64/OVMF_VARS.4m.fd", work / f"{name}.vars")
            command += ["-drive", "if=pflash,format=raw,readonly=on,file=/usr/share/edk2/x64/OVMF_CODE.4m.fd",
                        "-drive", f"if=pflash,format=raw,file={work}/{name}.vars"]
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


def boot(name, extra=(), measure=False, keep=True):
    machine = Machine(name, extra, measure)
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
check("the PC powers off", finish(machine, 900 if edition == "lite" else 240))
print(machine.log())

if not iso and not encrypt:
    # Same system, with huge pages only for the programs that ask for them.
    advice = "w /sys/kernel/mm/transparent_hugepage/enabled - - - - madvise\n"
    second, _, _ = boot("second", {"tmpfiles.extra": advice}, keep=False)
    session(second)
    finish(second, 240)
    print(f"HUGEPAGES always: {value(machine.log(), 'memory-used')} | madvise: {value(second.log(), 'memory-used')} "
          f"[{value(second.log(), 'hugepages')}]")
for file in work.glob("*.ppm"):
    os.remove(file)
sys.exit(failed)
