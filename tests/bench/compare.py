"""Reads the logs of kernel_vm.sh: compare.py DIRECTORY (one folder per machine).

Each round has one start of linux-zen and two of linux. "zen" is the difference
between linux-zen and the mean of the two; "noise" is the difference between the
two identical ones. A result counts only if zen is clearly beyond the noise.
"""
import collections
import glob
import os
import random
import statistics
import sys

# Lower is better, except for these.
HIGHER = {"pipe.per_s", "spawn.per_s", "memory.available_mb"}
SKIP = {"memory_full.sum", "memory_full.code", "end.ok"}


def read(path):
    values = {}
    for line in open(path, encoding="utf-8", errors="replace"):
        words = line.split()
        if len(words) < 3 or words[0] != "BENCH" or words[1] in ("kernel", "settings"):
            continue
        for word in words[2:]:
            key, _, value = word.partition("=")
            values[f"{words[1]}.{key}"] = float(value)
    return values


def interval(values):
    chooser = random.Random(1)
    means = sorted(statistics.mean(chooser.choices(values, k=len(values))) for _ in range(4000))
    return means[100], means[3899]


rounds = []
for machine in sorted(glob.glob(os.path.join(sys.argv[1], "*", ""))):
    found = collections.defaultdict(dict)
    for path in glob.glob(machine + "*-*-linux*.log"):
        number, slot, name = os.path.basename(path)[:-4].split("-", 2)
        found[number][(name, slot)] = read(path)
    for logs in found.values():
        arch = [v for (name, _), v in sorted(logs.items()) if name == "linux"]
        zen = [v for (name, _), v in logs.items() if name == "linux-zen"]
        if len(arch) == 2 and len(zen) == 1:
            rounds.append((os.path.basename(os.path.dirname(machine)), arch, zen[0]))
print(f"{len(rounds)} rounds, {len({r[0] for r in rounds})} machines")
print(f"{'measure':34} {'linux':>10} {'zen':>10} {'zen-linux':>10} {'95 %':>21} {'noise':>9} {'better':>7}")
for key in rounds[0][2]:
    if key in SKIP:
        continue
    pairs = [(statistics.mean(a[key] for a in arch), zen[key], arch[0][key] - arch[1][key]) for _, arch, zen in rounds]
    gaps = [z - a for a, z, _ in pairs]
    low, high = interval(gaps)
    better = sum((g > 0) == (key in HIGHER) for g in gaps if g)
    verdict = "" if low <= 0 <= high else ("  zen better" if (low > 0) == (key in HIGHER) else "  zen worse")
    print(f"{key:34} {statistics.mean(p[0] for p in pairs):10.2f} {statistics.mean(p[1] for p in pairs):10.2f} "
          f"{statistics.mean(gaps):+10.2f} [{low:+9.2f},{high:+9.2f}] {statistics.mean(abs(p[2]) for p in pairs):9.2f} "
          f"{better:3}/{sum(1 for g in gaps if g):<3}{verdict}")
