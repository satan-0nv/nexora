# Compares the linux and linux-zen kernels of Arch: same virtual machine, same
# disk, same settings, started in turn. Arch runs twice per round, so that the
# difference between two identical kernels gives the noise of the measure.
#   kernel_vm.sh ROUNDS OUTPUT [PACKAGE]    PACKAGE: a kernel to measure instead of linux-zen
set -euo pipefail
rounds="$1" out="$2" package="${3:-}" other=linux-zen
[[ -z "$package" ]] || other=linux-nexora
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
[[ -w /dev/kvm ]] || { echo "No /dev/kvm: the measures would mean nothing." >&2; exit 1; }

echo "::group::Test machine"
sed -i '/^NoExtract/d' /etc/pacman.conf
pacman -Syu --noconfirm --needed arch-install-scripts e2fsprogs qemu-system-x86 >/dev/null
root=/var/tmp/root
mkdir -p "$root"
kernels=(linux linux-zen)
[[ -z "$package" ]] || kernels=(linux)
pacstrap -c "$root" base gcc "${kernels[@]}" >/tmp/pacstrap.log 2>&1 || { tail -n 30 /tmp/pacstrap.log; exit 1; }
if [[ -n "$package" ]]; then pacstrap -U "$root" "$package" >/tmp/pacstrap.log 2>&1 || { tail -n 30 /tmp/pacstrap.log; exit 1; }; fi
du -sm "$root"/usr/lib/modules/* | tee "$out/size.txt"
mkdir "$root/bench"
cp "$src"/tests/bench/{kernel_bench.c,kernel_guest.sh} "$src/profile/airootfs/etc/sysctl.d/90-nexora.conf" "$root/bench/"
# The kernel starts this file by itself, so it needs its "#!" line.
sed -i "1i #!/usr/bin/env bash" "$root/bench/kernel_guest.sh"
chmod +x "$root/bench/kernel_guest.sh"
arch-chroot "$root" gcc -O2 -Wall -Wextra -Werror -o /bench/kernel_bench /bench/kernel_bench.c
printf 'MODULES=(virtio_pci virtio_blk ext4)\nHOOKS=(base)\nCOMPRESSION="cat"\n' >"$root/bench/initcpio.conf"
for dir in "$root"/usr/lib/modules/*/; do
    version="$(basename "$dir")" name="$(<"$dir/pkgbase")"
    arch-chroot "$root" mkinitcpio -k "$version" -c /bench/initcpio.conf -g "/bench/$name.img" >/dev/null
    cp "$dir/vmlinuz" "/var/tmp/$name.vmlinuz"; cp "$root/bench/$name.img" /var/tmp/
    echo "$name $version"
done
truncate -s 6G /var/tmp/disk.img
mkfs.ext4 -qF -d "$root" /var/tmp/disk.img
# Two processors on two different cores; the others are left to the host.
cpus="$(lscpu -p=CPU,CORE | awk -F, '!/^#/ && !seen[$2]++ { print $1 }' | head -n2 | paste -sd,)"
[[ "$cpus" == *,* ]] || cpus=0,1
{ lscpu | grep -E 'Model name|^CPU\(s\)|Thread|Hypervisor'; echo "cpus $cpus"; } | tee "$out/machine.txt"
echo "::endgroup::"

run() { # name log
    timeout 240 taskset -c "$cpus" qemu-system-x86_64 -accel kvm -cpu host -smp 2 -m 3072 -nographic -no-reboot -nic none \
        -drive file=/var/tmp/disk.img,format=raw,if=virtio,snapshot=on \
        -kernel "/var/tmp/$1.vmlinuz" -initrd "/var/tmp/$1.img" \
        -append "root=/dev/vda rw init=/bench/kernel_guest.sh console=ttyS0 quiet" </dev/null >"$2" 2>&1 || true
    grep -aq '^BENCH end ok=1' "$2" || { echo "$1 did not finish:"; tail -n 40 "$2"; return 1; }
}
run linux /tmp/warm.log
grep -a '^BENCH' /tmp/warm.log
orders=("linux $other linux" "linux linux $other" "$other linux linux")
for ((round = 0; round < rounds; round++)); do
    slot=0
    for name in ${orders[round % 3]}; do
        slot=$((slot + 1))
        run "$name" "$out/$round-$slot-$name.log"
    done
    echo "round $round done after $SECONDS s"
done
