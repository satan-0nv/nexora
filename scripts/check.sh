set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

shell_files=(scripts/*.sh profile/airootfs/usr/local/bin/* profile/airootfs/usr/local/lib/nexora/[a-z]*
             profile/airootfs/usr/local/lib/nexora/shim/* packaging/*/PKGBUILD
             profile/layers/*/airootfs/usr/local/bin/* tests/stage-fixtures.sh tests/integration/cli_fixtures.sh tests/integration/live_user.sh tests/integration/customize.sh
             tests/integration/tools.sh tests/integration/install_target.sh tests/integration/desktop_session.sh tests/integration/settings.sh tests/integration/installer.sh tests/integration/install_disk.sh tests/integration/installer_windows.sh tests/integration/printing.sh tests/integration/boot_vm.sh tests/integration/boot_probe.sh)
for file in "${shell_files[@]}"; do
    [[ -f "$file" ]] || continue
    bash -n "$file"
    printf 'OK shell syntax: %s\n' "$file"
done

# shellcheck source=scripts/editions.sh
source "$ROOT/scripts/editions.sh"

check_package_lists() {
    local list edition packages entry
    for list in profile/packages.x86_64 profile/layers/*/packages.x86_64; do
        awk -v file="$list" '
            { sub(/^[[:space:]]+/, ""); sub(/[[:space:]]+$/, "") }
            $0 == "" || /^#/ { next }
            !/^[A-Za-z0-9@._+-]+$/ { printf "Invalid package entry at %s:%d: %s\n", file, NR, $0 > "/dev/stderr"; bad = 1 }
            seen[$0]++ { printf "Duplicate package entry at %s:%d: %s\n", file, NR, $0 > "/dev/stderr"; bad = 1 }
            END { exit bad }
        ' "$list" || exit 1
    done

    for edition in "${NEXORA_EDITIONS[@]}"; do
        packages="$(nexora_edition_packages "$ROOT" "$edition")"
        while IFS= read -r entry; do
            grep -Fxq -- "$entry" <<<"$packages" || { echo "[$edition] required package missing: $entry" >&2; exit 1; }
        done < <(nexora_edition_required_packages "$edition")
        # Python is an internal dependency only; it is not a user application.
        for entry in python python-pip python-virtualenv python-pipx; do
            if grep -Fxq -- "$entry" <<<"$packages"; then
                echo "[$edition] Python must not be listed as a default application: $entry" >&2
                exit 1
            fi
        done
        printf 'OK package list (%s): %s packages\n' "$edition" "$(wc -l <<<"$packages")"
    done
}
check_package_lists

# XML files that XFCE reads must at least be well formed.
if command -v xmllint >/dev/null 2>&1; then
    find profile -name '*.xml' -o -name '*.svg' | while IFS= read -r file; do
        xmllint --noout "$file" || exit 1
    done
    echo "OK XML and SVG files"
else
    echo "SKIP xmllint (not installed)"
fi

bash "$ROOT/scripts/check-build-profile.sh"

bash tests/integration/customize.sh profile/layers/xfce/airootfs/usr/local/bin/nexora-customize \
    profile/layers/xfce-modern/airootfs/usr/share/nexora/layouts/centered.xml

bash tests/integration/tools.sh profile/airootfs/usr/local/bin
bash tests/integration/installer.sh profile/airootfs/usr/local/bin

bash tests/integration/live_user.sh profile/airootfs/usr/local/lib/nexora/create-live-user

if command -v desktop-file-validate >/dev/null 2>&1; then
    find profile -type f -name '*.desktop' -print0 \
        | xargs -0 -r -n1 desktop-file-validate
    echo "OK desktop entries"
else
    echo "SKIP desktop-file-validate (not installed)"
fi

echo "All NEXORA static checks passed."
