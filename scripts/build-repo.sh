#!/usr/bin/env bash
# Turns out/packages into a signed pacman repository in out/repo.
#   NEXORA_GPG_KEY=<fingerprint> scripts/build-repo.sh
# There is deliberately no way to produce an unsigned repository.
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
key="${NEXORA_GPG_KEY:-}"
[[ "$key" =~ ^[0-9A-Fa-f]{40}$ ]] || { echo "Set NEXORA_GPG_KEY to the full 40-digit key fingerprint." >&2; exit 1; }
gpg --batch --list-secret-keys "$key" >/dev/null 2>&1 || { echo "No secret key $key in this keyring." >&2; exit 1; }

shopt -s nullglob
packages=("$ROOT"/out/packages/nexora-*.pkg.tar.zst)
(( ${#packages[@]} )) || { echo "No package in out/packages. Run scripts/build-packages.sh first." >&2; exit 1; }

repo="$ROOT/out/repo"
rm -rf -- "$repo"
mkdir -p "$repo"
cp -- "${packages[@]}" "$repo/"
cd "$repo"
for package in *.pkg.tar.zst; do
    gpg --batch --yes --local-user "$key" --detach-sign --no-armor "$package"
    gpg --batch --verify "$package.sig" "$package"
done
repo-add --sign --key "$key" nexora.db.tar.gz ./*.pkg.tar.zst
# Release hosting does not keep symbolic links.
for name in nexora.db nexora.files; do
    for suffix in '' .sig; do
        [[ -e "$name.tar.gz$suffix" ]] || { echo "Missing $name.tar.gz$suffix" >&2; exit 1; }
        rm -f -- "$name$suffix"
        cp -- "$name.tar.gz$suffix" "$name$suffix"
    done
done
gpg --batch --armor --export "$key" >nexora.asc
printf '%s\n' "$key" >FINGERPRINT
echo "Signed repository ready in $repo"
