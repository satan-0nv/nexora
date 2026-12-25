"""A virtual PC for the tests: its power button, its screen, its keyboard, its serial port."""
import base64
import json
import socket
import subprocess
import time


class PC:
    """Starts at once. "script" runs inside, as root, and the disk is not changed for it.

    What the PC writes on its serial port is in log().
    """

    def __init__(self, name, work, shots, memory, hardware, script="", credentials=None, machine="q35"):
        self.name, self.work, self.shots = name, work, shots
        self.serial = work / f"{name}.serial"
        self.count = 0
        given = dict(credentials or {})
        if script:
            code = base64.b64encode(script.encode()).decode()
            # systemd takes these from the virtual hardware.
            given.setdefault("systemd.extra-unit.nexora-probe.service",
                             "[Unit]\nDescription=Boot test\nAfter=basic.target\n[Service]\nType=exec\n"
                             f"ExecStart=/bin/bash -c \"echo {code} | base64 -d >/run/probe; exec bash /run/probe\"\n")
            given.setdefault("systemd.unit-dropin.multi-user.target", "[Unit]\nWants=nexora-probe.service\n")
        command = ["qemu-system-x86_64", "-enable-kvm", "-cpu", "host", "-smp", "2", "-m", str(memory), "-machine", machine,
                   "-display", "none", "-device", "virtio-vga,xres=1280,yres=800", "-serial", f"file:{self.serial}",
                   "-qmp", f"unix:{work}/{name}.qmp,server=on,wait=off", *hardware]
        for number, (key, value) in enumerate(given.items()):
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
        file = self.work / f"{self.name}.ppm"
        self.send("screendump", filename=str(file))
        if label:
            self.count += 1
            self.send("screendump", filename=str(self.shots / f"{self.name}-{self.count:02d}-{label}.png"), format="png")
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
            time.sleep(0.5)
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

    def finish(self, seconds):
        """Waits until the PC is off. False when it had to be unplugged."""
        try:
            self.process.wait(seconds)
            return True
        except subprocess.TimeoutExpired:
            self.picture("stuck")
            self.unplug()
            return False

    def unplug(self):
        self.process.kill()
        self.process.wait()
