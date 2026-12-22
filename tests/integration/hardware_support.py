#!/usr/bin/env python3
"""Do the drivers of NEXORA know the chips sold in PCs since 2018?

Run inside an Arch system that has the kernel, the firmware and hwdata. Names
and numbers come from the public PCI list, not from this file: each line below
picks a family by name. The result counts chips, not PCs, and says that a
driver recognizes them, not that they work well.
"""
import fnmatch
import re
import subprocess
import sys
from pathlib import Path

GPU, WIFI, LAN, AUDIO, DSP, NVME = "03sc00i00", "02sc80i00", "02sc00i00", "04sc03i00", "04sc01i00", "01sc08i02"
FAMILIES = [
    # what, vendor, name, classes tried
    ("Intel graphics", "8086", r"\[(UHD Graphics|Iris|Iris Xe|Intel Graphics|Intel Arc|Arc )|Arc (A|B)\d+", [GPU]),
    ("AMD graphics", "1002", r"Vega|Navi|Picasso|Renoir|Lucienne|Cezanne|Barcelo|Rembrandt|Raphael|Phoenix|Hawk Point|Strix|Krackan|Granite Ridge|Mendocino|Van Gogh|Dragon Range", [GPU, "03sc80i00"]),
    ("NVIDIA graphics", "10de", r"^(TU|GA|AD|GB)\d+\w* \[(GeForce|Quadro|RTX|NVIDIA)", [GPU, "03sc02i00"]),
    ("Intel Wi-Fi", "8086", r"Wi-Fi [67]|CNVi WiFi|Wireless-AC 9\d\d\d", [WIFI]),
    ("Realtek Wi-Fi", "10ec", r"RTL8(821C|822B|822C|723D|852|851|922)\w*.*(Wireless|Wi-?Fi|802\.11)", [WIFI]),
    ("MediaTek Wi-Fi", "14c3", r"MT79(02|20|21|22|25|27)\w*.*(Wireless|Wi-?Fi|802\.11)", [WIFI]),
    ("Qualcomm Wi-Fi", "168c", r"QCA(6174|9377)\b.*(Wireless|802\.11)", [WIFI]),
    ("Qualcomm Wi-Fi 6 and 7", "17cb", r"(QCA6390|WCN6855|WCN785\d|QCNFA765).*", [WIFI]),
    ("Intel Ethernet", "8086", r"Ethernet Connection \(\d+\) I219|Ethernet Controller I22[56]", [LAN]),
    ("Realtek Ethernet", "10ec", r"RTL81(11/8168|25|26|27)\w*.*Ethernet|RTL8111.*Gigabit Ethernet", [LAN]),
    ("Other Ethernet", "1d6a", r"AQC1\d\d", [LAN]),
    ("Intel sound", "8086", r"(Cannon|Comet|Ice|Tiger|Rocket|Alder|Raptor|Meteor|Arrow|Lunar|Panther|Jasper|Gemini).*(cAVS|HD Audio|Smart Sound|High Definition Audio)", [AUDIO, DSP]),
    ("AMD sound", "1022", r"(HD Audio Controller|Audio Coprocessor)", [AUDIO, "04sc80i00"]),
    ("SSD", "144d", r"NVMe SSD Controller", [NVME]),
    ("Intel RST / VMD", "8086", r"Volume Management Device NVMe RAID", ["01sc04i00"]),
]


def pci_names():
    vendor, names = "", {}
    for line in Path("/usr/share/hwdata/pci.ids").read_text(errors="replace").splitlines():
        if line.startswith("C "):
            break
        if re.match(r"[0-9a-f]{4} ", line):
            vendor = line[:4]
        elif re.match(r"\t[0-9a-f]{4} ", line):
            names.setdefault(vendor, {})[line[1:5]] = line[5:].strip()
    return names


modules = next(p for p in Path("/usr/lib/modules").iterdir() if (p / "modules.alias").exists() and (p / "pkgbase").read_text().strip() == "linux")
aliases = {}
for line in [*(modules / "modules.alias").read_text().splitlines(), *(modules / "modules.builtin.alias").read_text().splitlines()] \
        if (modules / "modules.builtin.alias").exists() else (modules / "modules.alias").read_text().splitlines():
    part = line.split()
    if len(part) == 3 and part[1].startswith("pci:v"):
        aliases.setdefault(part[1][5:13], []).append((part[1], part[2]))
builtin = {re.sub(r"\.ko.*", "", Path(line).name).replace("-", "_") for line in (modules / "modules.builtin").read_text().splitlines()}


def drivers(vendor, device, classes):
    found = set()
    candidates = [a for key, group in aliases.items() if key in (f"{int(vendor, 16):08X}", ) or "*" in key for a in group]
    for kind in classes:
        name = f"pci:v{int(vendor, 16):08X}d{int(device, 16):08X}sv00000000sd00000000bc{kind}"
        found |= {module for pattern, module in candidates if fnmatch.fnmatchcase(name, pattern)}
    if NVME in classes and "nvme" in builtin:
        found.add("nvme")
    return found - {"pcieport", "ata_generic", "pata_acpi"}


total = known = 0
used = set()
names = pci_names()
for what, vendor, pattern, classes in FAMILIES:
    chips = {d: n for d, n in names[vendor].items() if re.search(pattern, n)}
    missing = []
    for device, name in chips.items():
        found = drivers(vendor, device, classes)
        used |= found
        if not found:
            missing.append(f"{vendor}:{device} {name}")
    total += len(chips)
    known += len(chips) - len(missing)
    print(f"{'ok  ' if chips and len(missing) <= len(chips) * .05 else 'LOOK'} hardware: {what}: {len(chips) - len(missing)}/{len(chips)}")
    for line in missing[:15]:
        print("     no driver:", line)

# A driver without its firmware file does not start. Drivers name every version
# they accept: one file per family is enough.
firmware = Path("/usr/lib/firmware")
for module in sorted(used):
    wanted = subprocess.run(["modinfo", "-k", modules.name, "-F", "firmware", module], capture_output=True, text=True).stdout.split()
    families = {}
    for file in wanted:
        there = "*" in file and any(firmware.glob(file + "*")) or any((firmware / (file + end)).exists() for end in ("", ".zst", ".xz"))
        family = re.sub(r"[-_]?\d+(\.\w+)?$", "", file)
        families[family] = families.get(family, False) or there
    lost = sorted(f for f, there in families.items() if not there)
    print(f"firmware {module}: {len(families) - len(lost)}/{len(families)}" + (f" missing: {', '.join(lost[:8])}" if lost else ""))

share = 100 * known / total
print(f"HARDWARE {known} of {total} chips have a driver ({share:.1f} %)")
# Measured on 2026-12-23: 97.2 %. The rest has no driver in the Arch kernel. The
# test guards that level; it does not prove that 99 % of all PCs work.
sys.exit(share < 97)
