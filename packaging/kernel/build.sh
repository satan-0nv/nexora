# Builds the kernel of NEXORA Lite into out/kernel, on Arch, as a normal user.
#   build.sh [VERSION]    the version of the linux package of Arch, today's by default
set -euo pipefail
here="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd -- "$here/../.." && pwd)"
(( EUID != 0 )) || { echo "Run build.sh as a normal user (makepkg refuses root)." >&2; exit 1; }
version="${1:-$(pacman -Si core/linux | awk '/^Version/ { print $3 }')}"
work="$root/out/kernel-build"
rm -rf -- "${work:?}"
mkdir -p "$work" "$root/out/kernel"
# Arch names the tag after the version of the package.
git -c advice.detachedHead=false clone -q --depth 1 --branch "$version" https://gitlab.archlinux.org/archlinux/packaging/packages/linux.git "$work/arch"
cp "$here/PKGBUILD" "$here/light.config" "$work/arch/config.x86_64" "$work/"
cp "$work/arch/PKGBUILD" "$work/arch.PKGBUILD"
# makepkg checks the signatures of kernel.org and of Arch with these keys, and
# accepts only the ones named in the recipe.
gpg --quiet --import "$work"/arch/keys/pgp/*.asc
cd "$work"
MAKEFLAGS="-j$(nproc)" PKGDEST="$root/out/kernel" makepkg --force --nodeps
ls -l "$root/out/kernel"
