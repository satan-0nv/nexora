#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
shopt -s nullglob
images=("$ROOT"/out/nexora-*-x86_64.iso)
if (( ${#images[@]} == 0 )); then
    echo "No NEXORA ISO found in out/. Build it first." >&2
    exit 1
fi
command -v qemu-system-x86_64 >/dev/null 2>&1 || {
    echo "Install qemu-desktop first." >&2
    exit 1
}

# Sort by version so 2.10.0 is selected after 2.9.0 (unlike plain lexical order).
mapfile -t images < <(printf '%s\n' "${images[@]}" | sort -V)
latest="${images[-1]}"
ram="${NEXORA_QEMU_RAM:-4096}"
cpus="${NEXORA_QEMU_CPUS:-2}"
[[ "$ram" =~ ^[0-9]+$ ]] && (( ram >= 1024 )) || {
    echo "NEXORA_QEMU_RAM must be an integer of at least 1024 (MiB)." >&2
    exit 2
}
[[ "$cpus" =~ ^[0-9]+$ ]] && (( cpus >= 1 && cpus <= 64 )) || {
    echo "NEXORA_QEMU_CPUS must be an integer between 1 and 64." >&2
    exit 2
}

args=(-m "$ram" -smp "$cpus" -cdrom "$latest" -boot menu=on,order=d \
      -nic user,model=virtio-net-pci -device virtio-vga)
if [[ -r /dev/kvm && -w /dev/kvm ]]; then
    args+=(-accel kvm -cpu host)
else
    echo "KVM is unavailable; using slower software emulation." >&2
    args+=(-accel tcg -cpu max)
fi
printf 'Starting %s (RAM: %s MiB, CPUs: %s)\n' "$latest" "$ram" "$cpus"
exec qemu-system-x86_64 "${args[@]}"
