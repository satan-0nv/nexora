# shellcheck shell=bash
# NEXORA editions. Sourced by build-iso.sh and the checks; not executable.
#
#   lite      XFCE, one plain taskbar, no shadows or gauges: for old or small machines.
#   standard  XFCE, modern taskbar with system monitor (default).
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
    /usr/share/nexora/software.list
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
    local common=(firefox archinstall python python-pip)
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

# The scripts in this repository have no "#!" line. An installed system cannot do
# without it: that line is how the menu, sudo and systemd know that bash must
# run the file. So it is written here, when the package or the ISO is made.
nexora_stage_interpreter() {
    local file
    for file in "$1"/usr/local/bin/* "$1"/usr/local/lib/nexora/* "$1"/etc/grub.d/*; do
        [[ -f "$file" && "$(head -c 2 -- "$file")" != '#!' ]] || continue
        sed -i '1i #!/usr/bin/env bash' "$file"
    done
}

# Plasma wants each wallpaper in a folder of its own, with a small description.
# It ignores links to pictures outside that folder, hence the copies.
nexora_stage_plasma_wallpapers() {
    local picture name folder
    for picture in "$1"/usr/share/backgrounds/nexora/*.jpg; do
        name="${picture##*/nexora-}"; name="${name%.jpg}"
        folder="$1/usr/share/wallpapers/NEXORA-$name"
        mkdir -p "$folder/contents/images"
        cp -- "$picture" "$folder/contents/images/2560x1440.jpg"
        printf '{"KPlugin":{"Id":"NEXORA-%s","Name":"NEXORA %s","License":"MIT"}}\n' "$name" "${name^}" >"$folder/metadata.json"
    done
}

# nexora_stage_icons ROOT: the Papirus icons with green folders. Only links:
# the pictures stay in the papirus-icon-theme package.
nexora_stage_icons() {
    local icons="$1/usr/share/icons" shade size name sizes=(22x22 24x24 32x32 48x48 64x64)
    local folders=(activities applications backup books cd code desktop development documents documents-open download download-open downloads
        drag-accept favorites games git image-people important linux locked mail music music-open network notes open photo pictures
        pictures-open print private projects public publicshare-open recent remote remote-open script sync tar templates templates-open
        torrent unlocked video videos videos-open visiting)
    for shade in Dark Light; do
        for size in "${sizes[@]}"; do
            mkdir -p "$icons/NEXORA-$shade/$size/places"
            ln -sfn "../../../Papirus/$size/places/folder-green.svg" "$icons/NEXORA-$shade/$size/places/folder.svg"
            ln -sfn "../../../Papirus/$size/places/folder-green.svg" "$icons/NEXORA-$shade/$size/places/inode-directory.svg"
            ln -sfn "../../../Papirus/$size/places/folder-green-public.svg" "$icons/NEXORA-$shade/$size/places/folder-publicshare.svg"
            for name in "${folders[@]}"; do
                ln -sfn "../../../Papirus/$size/places/folder-green-$name.svg" "$icons/NEXORA-$shade/$size/places/folder-$name.svg"
            done
            for name in desktop home home-open; do
                ln -sfn "../../../Papirus/$size/places/user-green-$name.svg" "$icons/NEXORA-$shade/$size/places/user-$name.svg"
            done
        done
        {
            printf '[Icon Theme]\nName=NEXORA %s\nComment=Papirus with green folders\nInherits=Papirus-%s,hicolor\nExample=folder\n' "$shade" "$shade"
            printf 'Directories='; printf '%s/places,' "${sizes[@]}"; echo
            for size in "${sizes[@]}"; do
                printf '\n[%s/places]\nContext=Places\nSize=%s\n' "$size" "${size%x*}"
                if [[ "$size" == 64x64 ]]; then printf 'Type=Scalable\nMinSize=64\nMaxSize=256\n'; else echo Type=Fixed; fi
            done
        } >"$icons/NEXORA-$shade/index.theme"
    done
}
