# shellcheck shell=bash
# NEXORA editions. Sourced by build-iso.sh and the checks; not executable.
#
#   lite      XFCE, one plain taskbar, no shadows or gauges: for old or small machines.
#   standard  XFCE, modern centered taskbar with system monitor (default).
#   full      KDE Plasma, floating dock, top bar and a large application set.
#
# Each edition is the common profile (profile/packages.x86_64, profile/airootfs)
# plus the layers listed below, applied in order.

NEXORA_EDITIONS=(lite standard full)
NEXORA_DEFAULT_EDITION=standard

# Files that only make sense on the live image; packages leave them out.
NEXORA_LIVE_ONLY=(
    /usr/local/lib/nexora/create-live-user
    /usr/local/lib/nexora/apply-target
    /usr/local/lib/nexora/configure-target
    /usr/local/lib/nexora/install-disk
    /usr/local/lib/nexora/install-text
    /usr/local/lib/nexora/shim
    /usr/local/bin/nexora-install
    /usr/share/applications/nexora-installer.desktop
    /etc/systemd/system/nexora-live-user.service
)

# Prints the layers of an edition, one per line. Fails for unknown names.
nexora_edition_layers() {
    case "$1" in
        lite) printf '%s\n' xfce xfce-lite ;;
        standard) printf '%s\n' xfce xfce-modern ;;
        full) printf '%s\n' plasma ;;
        *) return 1 ;;
    esac
}

# Display manager and session started by the live user's autologin.
nexora_edition_display_manager() {
    case "$1" in
        lite|standard) echo lightdm ;;
        full) echo sddm ;;
        *) return 1 ;;
    esac
}
nexora_edition_session() {
    case "$1" in
        lite|standard) echo xfce ;;
        full) echo plasma ;;
        *) return 1 ;;
    esac
}

# Applications every build of that edition must ship (checked before building).
nexora_edition_required_packages() {
    local common=(firefox archinstall)
    case "$1" in
        lite|standard)
            printf '%s\n' "${common[@]}" xfce4 thunar mousepad xfce4-terminal file-roller ristretto \
                xfce4-screenshooter evince galculator parole pavucontrol xfce4-taskmanager xfce4-settings \
                lightdm xfce4-whiskermenu-plugin
            ;;
        full)
            printf '%s\n' "${common[@]}" plasma-desktop plasma-workspace sddm dolphin konsole kate ark gwenview okular spectacle \
                kcalc haruna plasma-systemmonitor libreoffice-fresh
            ;;
        *) return 1 ;;
    esac
    [[ "$1" != standard ]] || printf '%s\n' xfce4-docklike-plugin xfce4-systemload-plugin
}

# Prints the merged, de-duplicated package list of an edition (common first).
nexora_edition_packages() {
    local root="$1" edition="$2" layer files=("$1/profile/packages.x86_64")
    while IFS= read -r layer; do
        files+=("$root/profile/layers/$layer/packages.x86_64")
    done < <(nexora_edition_layers "$edition")
    awk '
        { sub(/^[[:space:]]+/, ""); sub(/[[:space:]]+$/, "") }
        $0 == "" || /^#/ { next }
        !seen[$0]++ { print }
    ' "${files[@]}"
}

# Contents of /etc/nexora/edition.conf.
nexora_edition_conf() {
    printf 'EDITION=%s\nDISPLAY_MANAGER=%s\nSESSION=%s\n' "$1" \
        "$(nexora_edition_display_manager "$1")" "$(nexora_edition_session "$1")"
}

# Packages the installer puts on the target: everything but the installer.
nexora_edition_target_packages() {
    nexora_edition_packages "$1" "$2" | grep -Fxv archinstall
}
