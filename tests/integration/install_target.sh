# Real installation test, without a virtual machine. Run as root in a
# disposable privileged Arch container, with /target being a mount point:
#   install_target.sh EDITION
# It builds the packages, publishes them in a repository signed by a throwaway
# key, installs a base system and turns it into a NEXORA edition.
set -euo pipefail

edition="$1"
src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
check() { if eval "$2"; then printf 'ok   %s\n' "$1"; else printf 'FAIL %s\n' "$1" >&2; failed=1; fi; }
failed=0

echo "::group::Build the packages"
pacman -Syu --noconfirm --needed base-devel meson hwdata power-profiles-daemon systemd-libs gtk3 vte3 clang libbpf rust webkit2gtk-4.1 arch-install-scripts nftables gnupg
useradd -m builder
cp -r "$src" /home/builder/src
chown -R builder: /home/builder/src
runuser -u builder -- bash /home/builder/src/scripts/build-packages.sh
echo "::endgroup::"

echo "::group::Signed repository"
as_builder() { runuser -u builder -- env HOME=/home/builder "$@"; }
check 'an unsigned repository is refused' '! as_builder bash /home/builder/src/scripts/build-repo.sh 2>/dev/null'
as_builder gpg --batch --passphrase '' --quick-gen-key 'NEXORA throwaway test key' ed25519 sign 1d
key="$(as_builder gpg --batch --list-secret-keys --with-colons | awk -F: '$1 == "fpr" { print $10; exit }')"
as_builder NEXORA_GPG_KEY="$key" bash /home/builder/src/scripts/build-repo.sh
cp -r /home/builder/src/out/repo /srv/repo
pacman-key --init
pacman-key --populate archlinux
tool="$src/profile/airootfs/usr/local/bin/nexora-repo"
check 'a wrong fingerprint is refused' '! bash "$tool" file:///srv/repo /srv/repo/nexora.asc 0000000000000000000000000000000000000000'
check 'nothing was added to pacman' '! grep -q "^\[nexora\]" /etc/pacman.conf'
bash "$tool" file:///srv/repo /srv/repo/nexora.asc "$key"
pacman -Sy
check 'the repository lists the 6 packages' '[[ "$(pacman -Sl nexora | wc -l)" == 6 ]]'
check 'a signed package installs' 'pacman -S --noconfirm nexora && nexora version'
pacman -R --noconfirm nexora
rm -f /var/cache/pacman/pkg/nexora-*
# Same size, one byte changed: only the checksum and signature can tell.
printf '\377' | dd of=/srv/repo/nexora-2.0.0-1-x86_64.pkg.tar.zst bs=1 seek=9000 conv=notrunc status=none
check 'a modified package is refused' '! pacman -S --noconfirm nexora'
sed -i '/^\[nexora\]/,$d' /etc/pacman.conf
echo "::endgroup::"

echo "::group::Base system"
# The container image strips files (even pacman.conf) with NoExtract.
sed '/^NoExtract/d' /etc/pacman.conf >/tmp/pacstrap.conf
pacstrap -K -C /tmp/pacstrap.conf /target base sudo
[[ -s /target/etc/pacman.conf ]]
arch-chroot /target useradd -m -G wheel tester
install -d -o 1000 -g 1000 /target/home/tester/.config
echo mine >/target/home/tester/.config/kwinrc
chown 1000:1000 /target/home/tester/.config/kwinrc
# What archinstall leaves behind when swap is enabled.
echo '[zram0]' >/target/etc/systemd/zram-generator.conf
echo "::endgroup::"

echo "::group::Turn it into NEXORA $edition"
source "$src/scripts/editions.sh"
export NEXORA_DATA=/tmp/nexora-data
mkdir -p "$NEXORA_DATA/lists" "$NEXORA_DATA/packages"
nexora_edition_target_packages "$src" "$edition" >"$NEXORA_DATA/lists/$edition.list"
cp /home/builder/src/out/packages/nexora-{,apps-}[0-9]*.pkg.tar.zst "/home/builder/src/out/packages/nexora-desktop-$edition"-*.pkg.tar.zst "$NEXORA_DATA/packages/"
[[ "$edition" == lite ]] || cp /home/builder/src/out/packages/nexora-antivirus-app-*.pkg.tar.zst "$NEXORA_DATA/packages/"
# French on a keyboard that differs from the one used so far, as a user would.
printf '%s\n' 1 1 o Paris mon-pc | NEXORA_LANGUAGE_TOOL="$src/profile/airootfs/usr/local/bin/nexora-language" \
    bash "$src/profile/airootfs/usr/local/lib/nexora/configure-target" /target "$edition" us
bash "$src/profile/airootfs/usr/local/lib/nexora/apply-target" /target "$edition"
echo "::endgroup::"

in_target() { arch-chroot /target "$@"; }
manager="$(nexora_edition_display_manager "$edition")"
session="$(nexora_edition_session "$edition")"
home=/target/home/tester
check 'the NEXORA packages are installed' 'in_target pacman -Q nexora nexora-apps "nexora-desktop-$edition"'
check 'the larger antivirus window: Standard and Full only' '[[ "$edition" == lite ]] && ! in_target pacman -Q nexora-antivirus-app || in_target ldd /usr/bin/nexora-antivirus-app | grep -c "=> /" && ! in_target ldd /usr/bin/nexora-antivirus-app | grep "not found"'
check 'the shield has what it needs, and waits for the person' '! in_target ldd /usr/bin/nexora-shield | grep "not found" && [[ -s /target/usr/lib/nexora/shield.bpf && ! -e /target/etc/systemd/system/multi-user.target.wants/nexora-shield.service ]]'
check 'the VPN tool runs' '[[ "$(in_target nexora-vpn status --machine)" == *state=off* ]]'
check 'the VPN lock is off until asked' '[[ ! -e /target/etc/nexora/vpn-lock.conf ]] && ! in_target systemctl is-enabled nexora-vpn-lock.service >/dev/null'
check 'every NEXORA program finds its libraries' '! in_target bash -c "ldd /usr/bin/nexora-*" | grep "not found"'
check 'a new system has no restore point, and says why' 'in_target nexora-snapshots status; (( $? == 3 ))'
check 'the restore points are ready for the next start' '[[ -L /target/usr/lib/systemd/system/multi-user.target.wants/nexora-snapshots.service && -s /target/usr/share/libalpm/hooks/00-nexora-snapshots.hook && -x /target/etc/grub.d/42_nexora ]]'
check 'the NEXORA icons are in the icon index' '(for icon in nexora-logo org.nexora.security org.nexora.antivirus org.nexora.backup org.nexora.snapshots org.nexora.vpn org.nexora.terminal; do grep -aqF "$icon" /target/usr/share/icons/hicolor/icon-theme.cache || { echo "missing: $icon"; exit 1; }; done)'
check 'every installed script says that bash runs it' '[[ -z "$(find /target/usr/local/bin /target/usr/local/lib/nexora -type f -exec sh -c "[ \"\$(head -c 2 \"\$1\")\" = \"#!\" ] || echo \"\$1\"" _ {} \;)" ]]'
check 'the security tool runs' 'in_target nexora-security status | tee /dev/stderr | grep "Chaque paquet doit être signé"'
check 'a new system has only its original files' 'in_target nexora-security integrity | tee /dev/stderr | grep "tous comme" || { stat -c "%n %a %U:%G" /target/usr/lib/utempter/utempter; in_target pacman -Qkk 2>&1 | grep "^warning" | grep -v "Modification time" | head -n 20; false; }'
check 'AppArmor waits until asked' '! in_target systemctl is-enabled apparmor.service >/dev/null && ! grep -rs "lsm=" /target/etc/default/grub /target/boot/loader/entries'
check 'the terminal runs' 'in_target nexora-terminal --version'
check 'no dependency is missing' 'in_target pacman -Dk'
check 'the native tool runs' 'in_target nexora version'
check "the $manager login screen starts at boot" '[[ "$(readlink /target/etc/systemd/system/display-manager.service)" == *"/$manager.service" ]]'
check 'graphical boot' '[[ "$(in_target systemctl get-default)" == graphical.target ]]'
check 'the desktop session exists' '[[ -f "/target/usr/share/xsessions/$session.desktop" || -f "/target/usr/share/wayland-sessions/$session.desktop" ]]'
for service in NetworkManager bluetooth power-profiles-daemon nexora-firewall nexora-auto-performance; do
    check "$service is enabled" 'in_target systemctl is-enabled "$service.service" >/dev/null'
done
check 'the system speaks French' 'grep -qx "LANG=fr_FR.UTF-8" /target/etc/locale.conf && in_target locale -a | grep -i "^fr_FR.utf8" >/dev/null'
check 'AZERTY on the console and the desktop' 'grep -qx "KEYMAP=fr-latin1" /target/etc/vconsole.conf && grep -q "\"fr\"" /target/etc/X11/xorg.conf.d/00-keyboard.conf'
check 'time zone and computer name' '[[ "$(readlink /target/etc/localtime)" == */Europe/Paris && "$(cat /target/etc/hostname)" == mon-pc ]]'
check 'udev accepts the charger rule' 'in_target udevadm verify /etc/udev/rules.d/90-nexora-power.rules'
check 'the screen lock of the live image is not installed' '! grep -rqs "Live ISO only" /target/etc/xdg'
check 'Firefox telemetry is off' 'grep -q "\"DisableTelemetry\": true" /target/etc/firefox/policies/policies.json'
check 'printing starts on demand' 'in_target systemctl is-enabled cups.socket >/dev/null && ! in_target systemctl is-enabled cups.service >/dev/null 2>&1 && [[ -e "/target$(readlink /target/etc/systemd/system/dbus-org.freedesktop.Avahi.service)" ]]'
check 'the print server settings are valid' 'in_target cupsd -t'
check 'no printer service listens on the network' '! in_target pacman -Q cups-browsed 2>/dev/null && ! grep -E "^(Listen|Port)" /target/etc/cups/cupsd.conf | grep -vE "localhost|/run/cups"'
if [[ "$edition" == full ]]; then window_manager=kwin_wayland; else window_manager=xfwm4; fi
check 'the memory guard is enabled' 'in_target systemctl is-enabled earlyoom.service'
check 'systemd accepts the memory guard' 'in_target systemd-analyze verify --man=no /usr/lib/systemd/system/earlyoom.service'
check 'systemd reads the NEXORA rules of the memory guard' 'in_target systemd-analyze cat-config systemd/system/earlyoom.service | grep "avoid" >/dev/null'
# The real rules, with limits that are always reached, only printing the choice.
guard="$(sed -n 's/^ExecStart=\/usr\/bin\/earlyoom //p' /target/etc/systemd/system/earlyoom.service.d/10-nexora.conf | sed 's/\$\$/$/g; s/-m 5,2 -s 10,5/-m 99,98 -s 100,99/')"
check 'the memory guard closes the big program, not the desktop' '
    mkdir -p /tmp/guard; cp /usr/bin/tail /tmp/guard/bigprogram; cp /usr/bin/tail "/tmp/guard/$window_manager"
    { head -c 150M /dev/zero; sleep 12; } | /tmp/guard/bigprogram >/dev/null & { head -c 250M /dev/zero; sleep 12; } | "/tmp/guard/$window_manager" >/dev/null &
    sleep 3; eval "timeout 4 /target/usr/bin/earlyoom --dryrun $guard" >/tmp/guard/log 2>&1 || true
    grep -m3 "sending" /tmp/guard/log || tail -n 5 /tmp/guard/log
    grep "sending.*bigprogram" /tmp/guard/log >/dev/null && ! grep "sending.*$window_manager" /tmp/guard/log >/dev/null'
if [[ "$edition" != lite ]]; then
    check 'firmware updates run only on request' '[[ -x /target/usr/bin/fwupdmgr ]] && ! in_target systemctl is-enabled fwupd-refresh.timer >/dev/null 2>&1'
    check 'firmware files are not shared with the network' '[[ "$(readlink /target/etc/systemd/system/passim.service)" == /dev/null ]]'
    check 'the fallback kernel exists' 'in_target pacman -Sp linux-lts linux-lts-headers >/dev/null'
    check 'French spelling' '[[ "$(printf "Voici une ortografe\n" | in_target env LANG=C.UTF-8 hunspell -d fr_FR -l)" == ortografe ]]'
    check 'English spelling' '[[ "$(printf "This is wrng\n" | in_target env LANG=C.UTF-8 hunspell -d en_US -l)" == wrng ]]'
    for letters in zh-cn ja ko; do check "letters: $letters" "in_target fc-list :lang=$letters family | grep Noto >/dev/null"; done
    check 'the text of the system keeps its font' '[[ "$(in_target fc-match sans-serif)" != *CJK* ]]'
    check 'drivers for older printers' 'in_target test -x /usr/lib/cups/driver/foomatic && [[ -n "$(find /target/usr/lib/cups/driver -name "gutenprint*")" ]]'
    check 'driverless scanners are supported' 'in_target scanimage --version >/dev/null && grep -qx airscan /target/etc/sane.d/dll.d/airscan'
fi
if [[ "$edition" == standard ]]; then
    check 'printer window without a permanent applet' '[[ -f /target/usr/share/applications/system-config-printer.desktop ]] && grep -qx "Hidden=true" "$home/.config/autostart/print-applet.desktop"'
fi
if [[ "$edition" == full ]]; then
    check 'the phone can be allowed by name' '[[ -x /target/usr/bin/kdeconnect-cli ]]'
else
    check 'no development tools' '! in_target pacman -Q git 2>/dev/null && ! in_target pacman -Q gcc 2>/dev/null'
fi
check 'no app store' '! in_target pacman -Q discover 2>/dev/null'
check 'the disk is trimmed every week' 'in_target systemctl is-enabled fstrim.timer >/dev/null'
check 'Python and pip work' 'in_target python -c "import sys, ssl, sqlite3, venv; assert sys.version_info >= (3, 14)" && in_target pip --version'
in_target python --version
check 'Firefox is in French' 'in_target pacman -Q firefox-i18n-fr'
check 'systemd accepts the NEXORA units' 'in_target systemd-analyze verify /etc/systemd/system/nexora-firewall.service /etc/systemd/system/nexora-auto-performance.service'
check 'the user has the NEXORA settings' '[[ -f "$home/.config/autostart/nexora-welcome.desktop" ]]'
check 'the user owns the files' '[[ -z "$(find "$home" ! -uid 1000)" ]]'
check 'existing user files are kept' '[[ "$(cat "$home/.config/kwinrc")" == mine ]]'
check 'zram settings from archinstall are kept' '[[ "$(cat /target/etc/systemd/zram-generator.conf)" == "[zram0]" ]]'
check 'no live user, autologin or passwordless sudo' '! grep -q nexora-live /target/etc/passwd && ! grep -rqs "NOPASSWD\|autologin-user=\|^\[Autologin\]" /target/etc/sudoers.d /target/etc/lightdm/lightdm.conf.d /target/etc/sddm.conf.d'
check 'no live-only file' '[[ ! -e /target/usr/local/bin/nexora-install && ! -e /target/usr/local/lib/nexora/install-disk && ! -e /target/usr/local/lib/nexora/install-text && ! -e /target/usr/local/lib/nexora/create-live-user && ! -e /target/usr/local/lib/nexora/configure-target ]]'
check 'no installer leftovers' '[[ -z "$(find /target/var/cache -maxdepth 1 -name "nexora.*")" ]]'
if [[ "$session" == xfce ]]; then
    check 'every panel plugin exists' '
        missing=0
        for plugin in $(sed -n "s/.*name=\"plugin-[0-9]*\" type=\"string\" value=\"\([a-z-]*\)\".*/\1/p" "$home/.config/xfce4/xfconf/xfce-perchannel-xml/xfce4-panel.xml" /target/usr/share/nexora/layouts/*.xml 2>/dev/null | sort -u); do
            [[ -f "/target/usr/share/xfce4/panel/plugins/$plugin.desktop" ]] || { echo "missing plugin: $plugin"; missing=1; }
        done; (( missing == 0 ))'
    check 'no broken folder icon' '[[ -z "$(find /target/usr/share/icons/NEXORA-* -xtype l)" ]]'
    check 'theme, icons and cursor exist' '[[ -d /target/usr/share/themes/Orchis-Dark/xfwm4 && -d /target/usr/share/themes/Orchis-Light/xfwm4 && -e /target/usr/share/icons/NEXORA-Dark/48x48/places/folder.svg && -d /target/usr/share/icons/Papirus-Dark && -d /target/usr/share/icons/capitaine-cursors ]]'
fi
missing_apps=0
while IFS='=' read -r _ app; do
    [[ -z "$app" || -f "/target/usr/share/applications/$app" || -L "/target/usr/share/applications/$app" ]] || { echo "missing: $app"; missing_apps=1; }
done < <(grep -v '^[#[]' /target/etc/xdg/mimeapps.list)
check 'every default application exists' '(( missing_apps == 0 ))'

echo "--- firewall, drivers and gaming packages"
check 'the kernel accepts the firewall rules' 'in_target /usr/local/bin/nexora-firewall apply && nft list table inet nexora | grep "policy drop" >/dev/null'
check 'the rules can be applied twice' 'in_target /usr/local/bin/nexora-firewall apply'
echo '99999/tcp' >/target/etc/nexora/firewall.ports
check 'a bad port does not open the firewall' 'in_target /usr/local/bin/nexora-firewall apply && nft list table inet nexora | grep "policy drop" >/dev/null'
printf '%s\n' 1714-1764/tcp 022/tcp >/target/etc/nexora/firewall.ports
check 'opened ports are accepted by the kernel' 'in_target /usr/local/bin/nexora-firewall apply && nft list table inet nexora | grep "1714-1764" >/dev/null && nft list table inet nexora | grep "tcp dport 22" >/dev/null'
rm -f /target/etc/nexora/firewall.ports
check 'user settings survive package upgrades' 'in_target pacman -Qii "nexora-desktop-$edition" | grep "/etc/sysctl.d/90-nexora.conf" >/dev/null'
check 'the firewall can be removed' 'in_target /usr/local/bin/nexora-firewall clear && ! nft list table inet nexora 2>/dev/null'
sed -i '/^#\[multilib\]/,/^#Include/ s/^#//' /target/etc/pacman.conf
if ! grep -q '^\[multilib\]' /target/etc/pacman.conf; then printf '\n[multilib]\nInclude = /etc/pacman.d/mirrorlist\n' >>/target/etc/pacman.conf; fi
in_target pacman -Sy
check 'NVIDIA packages resolve' 'in_target pacman -Sp nvidia-open nvidia-utils nvidia-settings nvidia-prime lib32-nvidia-utils >/dev/null && in_target pacman -Sp nvidia-open-dkms linux-headers >/dev/null'
check 'gaming packages resolve' 'in_target pacman -Sp $(sed -n "/^packages=(/,/)/p" "$src/profile/airootfs/usr/local/bin/nexora-gaming" | tr -d "()" | sed "s/packages=//") >/dev/null'
check 'every translation resolves' 'in_target pacman -Sp firefox-i18n-{fr,en-gb,es-es,de,it,pt-pt,pt-br} libreoffice-fresh-{fr,en-gb,es,de,it,pt,pt-br} >/dev/null'
check 'every console keyboard, time zone and locale exists' '
    missing=0
    while IFS="|" read -r _ locale _ _ keymap zone _; do
        [[ -n "$(find /target/usr/share/kbd/keymaps -name "$keymap.map*")" && -s "/target/usr/share/zoneinfo/$zone" && -s "/target/usr/share/i18n/locales/$locale" ]] || { echo "missing: $locale $keymap $zone"; missing=1; }
    done < <(bash "$src/profile/airootfs/usr/local/bin/nexora-language" --table); (( missing == 0 ))'

(( failed == 0 )) && echo "Installation test passed ($edition)."
exit "$failed"
