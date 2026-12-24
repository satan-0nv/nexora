# Breaks the protections of a throwaway system one by one, and looks whether the
# security tool sees it. A check that is always green would be worse than none.
set -uo pipefail
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
shots="${1:-/tmp/shots}"; mkdir -p "$shots"
failed=0
check() { local begin=$SECONDS; if (eval "$2") >/tmp/check.log 2>&1; then echo "ok   security: $1 ($((SECONDS - begin)) s)"; else echo "FAIL security: $1"; tail -n 12 /tmp/check.log | cut -c1-400; failed=1; fi; }

echo "::group::Packages"
sed -i '/^NoExtract/d' /etc/pacman.conf
pacman -Syu --noconfirm --needed base-devel meson gtk3 vte3 clang libbpf networkmanager networkmanager-openvpn nftables iproute2 polkit curl python arch-audit pacman-contrib clamav libutempter \
    xorg-server-xvfb xdotool imagemagick adwaita-icon-theme ttf-dejavu desktop-file-utils less >/dev/null || exit 1
useradd -m builder
cp -r "$src" /home/builder/src && chown -R builder: /home/builder/src
runuser -u builder -- bash -c 'cd /home/builder/src/packaging/apps && PKGDEST=/tmp makepkg --force --nodeps' || exit 1
pacman -U --noconfirm /tmp/nexora-apps-*.pkg.tar.zst >/dev/null || exit 1
echo "::endgroup::"
work="$(mktemp -d)"; chmod 755 "$work"; cd "$work" || exit 1
mkdir -p /etc/nexora
firewall() { bash "$src/profile/airootfs/usr/local/bin/nexora-firewall" "$@"; }
level() { nexora-security status --machine | awk -F'\t' -v id="$1" '$1 == id { print $2 }'; }
text() { nexora-security status --machine | awk -F'\t' -v id="$1" '$1 == id { print $4 }'; }

check 'every point answers' '(( $(nexora-security status --machine | awk -F"\t" "NF == 5 && length(\$4)" | wc -l) == 10 ))'
check 'the policy and the menu entry are valid' 'desktop-file-validate /usr/share/applications/org.nexora.security.desktop && python -c "import xml.dom.minidom as x; x.parse(\"/usr/share/polkit-1/actions/org.nexora.security.policy\")"'

check 'the USB rule and the start of the alerts are valid' 'desktop-file-validate /etc/xdg/autostart/org.nexora.security.alerts.desktop && udevadm verify --resolve-names=never /usr/lib/udev/rules.d/90-nexora-usb.rules'
nexora-security usb on
check 'usb: blocking is turned on, and shown' '[[ -e /etc/nexora/usb-block && "$(level usb)" == good && "$(nexora-security usb --machine | head -n1)" == on ]]'
check 'usb: the list is readable without root, the change is not' 'runuser -u builder -- nexora-security usb | grep "inconnues sont bloquées" && ! runuser -u builder -- nexora-security usb off </dev/null && [[ -e /etc/nexora/usb-block ]]'
nexora-security usb off
check 'usb: turned off' '[[ ! -e /etc/nexora/usb-block && "$(level usb)" == info ]]'
check 'alerts: without a journal, says so' '! nexora-security alerts >none.txt 2>&1; cat none.txt; grep "Non vérifié" none.txt'
check 'alerts: each person decides' 'runuser -u builder -- env HOME=/home/builder nexora-security alerts off && [[ -e /home/builder/.config/nexora/security-alerts-off ]] && runuser -u builder -- env HOME=/home/builder nexora-security alerts on && [[ ! -e /home/builder/.config/nexora/security-alerts-off ]]'

python -m http.server 8080 --bind 0.0.0.0 >/dev/null 2>&1 & sleep 1
nft flush ruleset
check 'firewall off, a program can be reached: critical' '[[ "$(level firewall)" == critical && "$(text firewall)" == *"(port 8080)"* ]]'
check 'the summary follows' 'nexora-security status | head -n1 | grep Critique'
firewall apply
check 'firewall on: normal' '[[ "$(level firewall)" == good ]]'
echo '8080/tcp' >/etc/nexora/firewall.ports; firewall apply
check 'open port: named with its program' '[[ "$(level firewall)" == info && "$(text firewall)" == *"8080/tcp (python"* ]]'
nft delete table inet nexora
check 'rules removed behind its back: seen' '[[ "$(level firewall)" == critical ]]'
rm /etc/nexora/firewall.ports; firewall apply
# Only the applications are installed here: the security tool needs the other half.
{ echo '#!/usr/bin/env bash'; cat "$src/profile/airootfs/usr/local/bin/nexora-firewall"; } >/usr/local/bin/nexora-firewall
chmod 755 /usr/local/bin/nexora-firewall
nexora-security firewall allow kdeconnect
check 'phone: both ranges are open for real' '[[ "$(nft list table inet nexora | grep -c "dport 1714-1764 accept")" == 2 ]]'
nexora-security firewall deny kdeconnect
check 'phone: both are closed again' '! nft list table inet nexora | grep 1714 >/dev/null'
rm /usr/local/bin/nexora-firewall /etc/nexora/firewall.ports; firewall apply

check 'packages are signed' '[[ "$(level packages)" != critical ]]'
cp /etc/pacman.conf saved.conf; sed -i 's/^SigLevel.*/SigLevel = Never/' /etc/pacman.conf
check 'signatures turned off: critical' '[[ "$(level packages)" == critical ]]'
cp saved.conf /etc/pacman.conf
printf '[extra-repo]\nSigLevel = Optional TrustAll\nServer = file:///nowhere\n' >>/etc/pacman.conf
check 'one repository without signature: critical, and named' '[[ "$(level packages)" == critical && "$(text packages)" == *extra-repo* ]]'
cp saved.conf /etc/pacman.conf

echo 'builder:secret-1' | chpasswd
check 'accounts: normal' '[[ "$(level accounts)" == good ]] || { text accounts; false; }'
passwd -d builder >/dev/null
check 'an account without a password: critical' '[[ "$(level accounts)" == critical ]]'
echo 'builder:secret-1' | chpasswd
echo 'builder ALL=(ALL) NOPASSWD: ALL' >/etc/sudoers.d/test; chmod 440 /etc/sudoers.d/test
check 'sudo without a password: attention' '[[ "$(level accounts)" == attention ]]'
rm /etc/sudoers.d/test

check 'without root: says what it could not check' 'runuser -u builder -- nexora-security status >user.txt; grep -F "[Non vérifié] Pare-feu" user.txt && grep -F "[Non vérifié] Comptes" user.txt && ! grep -F "Rien à signaler" user.txt'

pacman -S --noconfirm less >/dev/null 2>&1
nexora-security integrity >clean.txt
check 'integrity: an untouched file is not listed' '! grep -F /usr/bin/less clean.txt'
cp -p /usr/bin/less less.copy; printf 'X' | dd of=/usr/bin/less bs=1 seek=5000 conv=notrunc 2>/dev/null; touch -r less.copy /usr/bin/less
check 'integrity: one changed byte, same size and date' 'nexora-security integrity >changed.txt; [[ $? == 6 ]] && sed -n "/contenu/,/^\$/p" changed.txt | tee /dev/stderr | grep -F /usr/bin/less'
cp -p less.copy /usr/bin/less; chmod 4755 /usr/bin/less
check 'integrity: more rights than before' 'nexora-security integrity >rights.txt; sed -n "/droits/,/^\$/p" rights.txt | tee /dev/stderr | grep -F /usr/bin/less'
chmod 755 /usr/bin/less
# This one is allowed a single change of rights. More than that must be seen.
helper=/usr/lib/utempter/utempter
chown root:utmp $helper; chmod 2755 $helper
check 'integrity: the usual rights of utempter' '[[ -f $helper ]] && ! nexora-security integrity | grep -F $helper'
chmod 6755 $helper
check 'integrity: too many rights on utempter' 'nexora-security integrity >helper.txt; grep -F $helper helper.txt'
chmod 2755 $helper

mkdir -p files/sub; echo bonjour >files/fine.txt
# Not a real virus: a sentence, and a signature that looks for it.
printf 'NEXORA-HARMLESS-TEST-FILE' >"files/sub/un fichier; étrange.bin"
cp "files/sub/un fichier; étrange.bin" "$(printf 'files/latin-\351.bin')"
chmod -R a+rX files; rm -f /var/lib/clamav/*.c[lv]d
check 'scan: without signatures, no false good news' 'runuser -u builder -- nexora-security scan files; [[ $? == 3 ]]'
echo "Nexora.Test:0:*:$(printf 'NEXORA-HARMLESS-TEST-FILE' | od -An -tx1 | tr -d ' \n')" >/var/lib/clamav/test.ndb
check 'scan: a clean file' 'runuser -u builder -- nexora-security scan files/fine.txt | tee /dev/stderr | grep "Aucun virus connu"'
check 'scan: finds the files, whatever their names' 'runuser -u builder -- nexora-security scan files >found.txt; code=$?; cat found.txt; [[ $code == 6 ]] && grep -F "étrange.bin" found.txt && grep -F "latin-" found.txt && grep -F "suspects (2)" found.txt'
check 'scan: nothing is deleted' '(( $(find files -type f | wc -l) == 3 ))'
touch -d '20 days ago' /var/lib/clamav/test.ndb
check 'scan: old signatures are reported' 'nexora-security scan files/fine.txt | grep "20 jours"'
check 'scan: unknown file' '! nexora-security scan files/nothing'
chmod 000 files/fine.txt
check 'scan: a file that cannot be read is not called clean without a word' 'runuser -u builder -- nexora-security scan files/fine.txt >closed.txt 2>&1; cat closed.txt; grep -E "pas analysés|pas fiable" closed.txt && ! grep "Aucun virus" closed.txt'

check 'known problems: the real list of Arch Linux' 'runuser -u builder -- nexora-security updates >audit.txt; code=$?; head -n 12 audit.txt; [[ $code == 0 || $code == 6 ]] && grep -E "Failles connues|Aucune faille connue" audit.txt'
head -n 6 audit.txt
check 'bad commands are refused' '! nexora-security firewall && ! nexora-security firewall allow && ! nexora-security apparmor maybe && ! nexora-security scan && ! nexora-security nothing'

export DISPLAY=:9 HOME=/root XDG_RUNTIME_DIR=/tmp/run GTK_THEME=Adwaita:dark LANG=C.UTF-8 NO_AT_BRIDGE=1
mkdir -p /tmp/run; Xvfb :9 -screen 0 900x900x24 >/dev/null 2>&1 & sleep 1.5
nft flush ruleset
# The button for the phone is only there with KDE Connect.
printf '#!/bin/sh\n' >/usr/bin/kdeconnect-cli; chmod +x /usr/bin/kdeconnect-cli
nexora-security-center >gui.log 2>&1 & gui=$!
sleep 9; import -window root "$shots/security-critical.png"
check 'window: opens' 'xdotool search --onlyvisible --class nexora-security-center'
firewall apply
window="$(xdotool search --onlyvisible --class nexora-security-center | tail -n1)"
eval "$(xdotool getwindowgeometry --shell "$window" | grep -E '^(X|Y)=')"
xdotool mousemove "$((X + 26))" "$((Y + 24))" click 1
sleep 7; import -window root "$shots/security-on.png"
eval "$(xdotool getwindowgeometry --shell "$window" | grep -E '^(WIDTH|HEIGHT)=')"
xdotool mousemove "$((X + WIDTH / 2))" "$((Y + HEIGHT / 2))" click --repeat 25 --delay 40 5
sleep 1; import -window root "$shots/security-tools.png"
xdotool mousemove "$((X + WIDTH / 2))" "$((Y + HEIGHT - 38))" click 1; sleep 4
check 'window: the last button opens the VPN' 'xdotool search --onlyvisible --class nexora-vpn-center'
pkill -f nexora-vpn-center; sleep 1
xdotool mousemove "$((X + WIDTH / 2))" "$((Y + HEIGHT - 82))" click 1; sleep 3; import -window root "$shots/security-phone.png"
check 'window: the phone can be allowed' 'xdotool search --onlyvisible --name "Téléphone"'
xdotool key Escape; sleep 1
check 'window: no error message' 'kill -0 $gui && ! grep -iE "critical|assert|segfault" gui.log'
nexora-security-center --usb >>gui.log 2>&1 & sleep 9; import -window root "$shots/security-usb.png"
check 'window: an alert opens the list of sticks' 'xdotool search --onlyvisible --name "Clés USB"'
kill $gui; head -n 5 gui.log
nexora-security status
exit $failed
