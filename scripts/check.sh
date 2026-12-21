#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

shell_files=(scripts/*.sh profile/airootfs/usr/local/bin/nexora-performance profile/airootfs/usr/local/lib/nexora/create-live-user)
for file in "${shell_files[@]}"; do
    bash -n "$file"
    printf 'OK shell syntax: %s\n' "$file"
done

python3 - <<'PY'
from pathlib import Path
import re

package_file = Path("profile/packages.x86_64")
packages = []
for line_number, raw in enumerate(package_file.read_text(encoding="utf-8").splitlines(), 1):
    line = raw.strip()
    if not line or line.startswith("#"):
        continue
    if not re.fullmatch(r"[A-Za-z0-9@._+-]+", line):
        raise SystemExit(f"Invalid package entry at {package_file}:{line_number}: {raw!r}")
    packages.append(line)

duplicates = sorted({name for name in packages if packages.count(name) > 1})
if duplicates:
    raise SystemExit("Duplicate package entries: " + ", ".join(duplicates))

required = {"firefox", "python", "python-pip", "xfce4", "archinstall"}
missing = sorted(required - set(packages))
if missing:
    raise SystemExit("Required packages missing: " + ", ".join(missing))
print(f"OK package list: {len(packages)} unique packages")
PY

"$ROOT/scripts/check-build-profile.sh"

if command -v desktop-file-validate >/dev/null 2>&1; then
    find profile/airootfs/usr/share/applications -name '*.desktop' -print0 \
        | xargs -0 -r -n1 desktop-file-validate
    echo "OK desktop entries"
else
    echo "SKIP desktop-file-validate (not installed)"
fi

echo "All NEXORA static checks passed."
