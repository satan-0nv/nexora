#!/usr/bin/env python3
"""Lives with the disk that beside.sh has made: beside_vm.py DISK SHOTS

Every chapter is one start of the PC. beside_probe.sh works inside, and says on the
serial port what is right and what is not. Pictures of the screen go to SHOTS.
"""
import shutil
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "fixtures"))
from vm import PC  # noqa: E402

disk, shots = sys.argv[1], Path(sys.argv[2])
work = shots / "work"
failed = False
# The same memory for every start: the firmware keeps its settings, like a real one.
shutil.copy("/usr/share/edk2/x64/OVMF_VARS.4m.fd", work / "firmware.vars")


def check(name, good, detail=""):
    global failed
    print(("ok   " if good else "FAIL ") + f"beside: {name}" + (f" ({detail})" if detail and not good else ""), flush=True)
    failed = failed or not good


def start(chapter):
    probe = (HERE / "beside_probe.sh").read_text().replace("@CHAPTER@", chapter)
    return PC(chapter, work, shots, 2048, [
        "-no-reboot", "-nic", "user,model=virtio-net-pci", "-drive", f"file={disk},format=raw,if=virtio,cache=unsafe",
        "-drive", "if=pflash,format=raw,readonly=on,file=/usr/share/edk2/x64/OVMF_CODE.4m.fd",
        "-drive", f"if=pflash,format=raw,file={work}/firmware.vars"], probe)


def chapter(name, seconds, before=None, cut=False):
    global failed
    began = time.time()
    pc = start(name)
    if before:
        before(pc)
    if cut:
        ended = pc.wait_for("CUT NOW", seconds)
        pc.unplug()
    else:
        ended = pc.finish(seconds)
    log = pc.log().replace("\r", "")
    print(f"::group::{name} ({time.time() - began:.0f} s)\n{log[-6000:]}\n::endgroup::")
    for line in log.splitlines():
        if line.startswith(("ok   ", "FAIL ")):
            print(line, flush=True)
            failed = failed or line.startswith("FAIL ")
    check(f"{name}: goes to its end", ended and (cut or "CHAPTER DONE" in log))


def from_the_menu(pc):
    """"End" stops the countdown and goes to the last line, "Revenir en arrière"."""
    for _ in range(26):
        pc.press("end")
        time.sleep(0.3)
    pc.picture("menu")
    pc.press("ret")
    time.sleep(1.5)
    pc.picture("states")
    pc.press("ret")


chapter("first", 300)
chapter("trial", 300, before=from_the_menu)
chapter("kept", 420)
chapter("kernel", 420)
chapter("volumes", 420, cut=True)
chapter("cut", 300)
pc = start("windows")
check("Windows starts from the menu", pc.wait_for("WINDOWS STARTED", 60))
pc.picture("started")
pc.unplug()
pc = start("after")
check("only once: then NEXORA again", pc.wait_for("CHAPTER DONE", 120))
pc.finish(60)
for file in work.glob("*.ppm"):
    file.unlink()
sys.exit(failed)
