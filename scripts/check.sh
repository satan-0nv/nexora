#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

shell_files=(scripts/*.sh profile/airootfs/usr/local/bin/nexora-performance profile/airootfs/usr/local/lib/nexora/create-live-user tests/stage-fixtures.sh tests/integration/cli_fixtures.sh tests/integration/live_user.sh)
for file in "${shell_files[@]}"; do
    bash -n "$file"
    printf 'OK shell syntax: %s\n' "$file"
done

check_package_list() {
    local list="profile/packages.x86_64" packages entry
    packages="$(awk '
        { sub(/^[[:space:]]+/, ""); sub(/[[:space:]]+$/, "") }
        $0 == "" || /^#/ { next }
        !/^[A-Za-z0-9@._+-]+$/ { printf "Invalid package entry at line %d: %s\n", NR, $0 > "/dev/stderr"; bad = 1 }
        { print }
        END { exit bad }
    ' "$list")" || exit 1

    local duplicates
    duplicates="$(sort <<<"$packages" | uniq -d)"
    [[ -z "$duplicates" ]] || { printf 'Duplicate package entries:\n%s\n' "$duplicates" >&2; exit 1; }

    for entry in firefox xfce4 archinstall thunar mousepad xfce4-terminal file-roller ristretto \
                 xfce4-screenshooter evince galculator parole pavucontrol xfce4-taskmanager; do
        grep -Fxq -- "$entry" <<<"$packages" || { echo "Required package missing: $entry" >&2; exit 1; }
    done
    # Python is an internal dependency only (archinstall); it is not a user application.
    for entry in python python-pip python-virtualenv python-pipx; do
        if grep -Fxq -- "$entry" <<<"$packages"; then
            echo "Python must not be listed as a default application: $entry" >&2
            exit 1
        fi
    done
    printf 'OK package list: %s unique packages\n' "$(wc -l <<<"$packages")"
}
check_package_list

"$ROOT/scripts/check-build-profile.sh"

bash tests/integration/live_user.sh profile/airootfs/usr/local/lib/nexora/create-live-user

if command -v desktop-file-validate >/dev/null 2>&1; then
    find profile/airootfs/usr/share/applications -name '*.desktop' -print0 \
        | xargs -0 -r -n1 desktop-file-validate
    echo "OK desktop entries"
else
    echo "SKIP desktop-file-validate (not installed)"
fi

echo "All NEXORA static checks passed."
