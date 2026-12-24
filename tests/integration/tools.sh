# Checks the NEXORA command line tools against fixtures and stub programs.
set -euo pipefail

bin="$1"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
failed=0
check() { if eval "$2"; then printf 'ok   %s\n' "$1"; else printf 'FAIL %s\n' "$1" >&2; failed=1; fi; }

stubs="$work/stubs"
export LOG="$work/log" NEXORA_TEST=1
mkdir -p "$stubs"
for tool in sudo pacman timeshift flatpak locale-gen localectl nft systemctl; do
    printf '#!/usr/bin/env bash\nprintf "%s %%s\\n" "$*" >>"$LOG"\n' "$tool" >"$stubs/$tool"
done
printf '#!/usr/bin/env bash\nprintf "sudo %%s\\n" "$*" >>"$LOG"\nexec "$@"\n' >"$stubs/sudo"
printf '#!/usr/bin/env bash\n[[ "${1:-}" != -Q ]] || exit 1\nprintf "pacman %%s\\n" "$*" >>"$LOG"\n' >"$stubs/pacman"
printf '#!/usr/bin/env bash\nprintf "timeshift %%s\\n" "$*" >>"$LOG"\n[[ "${STUB_TIMESHIFT_FAIL:-0}" != 1 ]]\n' >"$stubs/timeshift"
printf '#!/usr/bin/env bash\n[[ "${1:-}" != list ]] || exit 1\nprintf "nft %%s\\n" "$*" >>"$LOG"\n' >"$stubs/nft"
chmod +x "$stubs"/*
PATH="$stubs:$PATH"

# --- drivers
export NEXORA_PCI="$work/pci" NEXORA_MODULES="$work/modules" NEXORA_PACMAN_CONF="$work/pacman.conf"
card() { mkdir -p "$NEXORA_PCI/$1"; echo "$2" >"$NEXORA_PCI/$1/vendor"; echo "$3" >"$NEXORA_PCI/$1/class"; echo "$4" >"$NEXORA_PCI/$1/device"; }
mkdir -p "$NEXORA_PCI" "$NEXORA_MODULES/6.1"; echo linux >"$NEXORA_MODULES/6.1/pkgbase"; : >"$NEXORA_PACMAN_CONF"
check 'drivers: no card' '[[ "$(bash "$bin/nexora-drivers" --status)" == none ]]'
card intel 0x8086 0x030000 0x4c8a
check 'drivers: Intel is not NVIDIA' '[[ "$(bash "$bin/nexora-drivers" --status)" == none ]]'
card audio 0x10de 0x040300 0x228b
check 'drivers: NVIDIA audio is not a graphics card' '[[ "$(bash "$bin/nexora-drivers" --status)" == none ]]'
card old 0x10de 0x030000 0x1c03
check 'drivers: GTX 1060 is legacy' '[[ "$(bash "$bin/nexora-drivers" --status)" == nvidia-legacy ]]'
check 'drivers: nothing installed on legacy cards' '! bash "$bin/nexora-drivers" --install --yes 2>/dev/null'
card new 0x10de 0x030200 0x2504
check 'drivers: RTX 3060 is supported' '[[ "$(bash "$bin/nexora-drivers" --status)" == nvidia-supported ]]'
: >"$LOG"; bash "$bin/nexora-drivers" --install --yes >/dev/null
check 'drivers: standard kernel uses the prebuilt module' 'grep -q "nvidia-open$" "$LOG" && ! grep -q dkms "$LOG"'
mkdir -p "$NEXORA_MODULES/6.1-lts"; echo linux-lts >"$NEXORA_MODULES/6.1-lts/pkgbase"
: >"$LOG"; bash "$bin/nexora-drivers" --install --yes >/dev/null
check 'drivers: the fallback kernel gets the driver too' 'grep -q "nvidia-open-dkms.* linux-headers.* linux-lts-headers\|nvidia-open-dkms.* linux-lts-headers.* linux-headers" "$LOG"'
mkdir -p "$NEXORA_MODULES/6.2"; echo linux-zen >"$NEXORA_MODULES/6.2/pkgbase"
: >"$LOG"; bash "$bin/nexora-drivers" --install --yes >/dev/null
check 'drivers: other kernels use DKMS and headers' 'grep -q "nvidia-open-dkms.*linux-zen-headers" "$LOG"'

# --- gaming
cat >"$NEXORA_PACMAN_CONF" <<'CONF'
[core]
Include = /etc/pacman.d/mirrorlist

#[multilib-testing]
#Include = /etc/pacman.d/mirrorlist

#[multilib]
#Include = /etc/pacman.d/mirrorlist

#[custom]
#SigLevel = Optional TrustAll
CONF
bash "$bin/nexora-gaming" --yes >/dev/null
check 'gaming: multilib is enabled' 'grep -A1 "^\[multilib\]$" "$NEXORA_PACMAN_CONF" | grep -q "^Include"'
check 'gaming: nothing else is enabled' '[[ "$(grep -c "^\[" "$NEXORA_PACMAN_CONF")" == 2 ]] && grep -q "^#SigLevel" "$NEXORA_PACMAN_CONF"'
check 'gaming: Steam is installed' 'grep -q "^pacman .* steam " "$LOG"'
mkdir -p "$work/live"
check 'gaming: refused on the live image' '! NEXORA_LIVE_MARKER="$work/live" bash "$bin/nexora-gaming" --yes 2>/dev/null'

# --- firmware
printf '#!/usr/bin/env bash\nprintf "fwupdmgr %%s\\n" "$*" >>"$LOG"\nfor option; do case "$option" in --no-unreported-check) ;; --*) exit 1 ;; esac; done\n[[ "$1" != get-updates ]] || exit "${STUB_UPDATES:-0}"\n[[ "$1" != refresh ]] || exit "${STUB_REFRESH:-0}"\n' >"$stubs/fwupdmgr"
chmod +x "$stubs/fwupdmgr"
: >"$LOG"; echo n | bash "$bin/nexora-firmware" >/dev/null
check 'firmware: nothing is installed without a yes' '! grep -q "fwupdmgr update" "$LOG"'
check 'firmware: --check installs nothing' 'echo o | bash "$bin/nexora-firmware" --check >/dev/null && ! grep -q "fwupdmgr update" "$LOG"'
check 'firmware: up to date is not an error' 'echo o | STUB_REFRESH=2 STUB_UPDATES=2 bash "$bin/nexora-firmware" >/dev/null && ! grep -q "fwupdmgr update" "$LOG"'
check 'firmware: a failed download is an error' '! echo o | STUB_REFRESH=1 bash "$bin/nexora-firmware" >/dev/null 2>&1 && ! grep -q "fwupdmgr update" "$LOG"'
check 'firmware: installed after a yes' 'echo o | bash "$bin/nexora-firmware" >/dev/null && grep -q "^fwupdmgr update" "$LOG"'
check 'firmware: refused on the live image' '! NEXORA_LIVE_MARKER="$work/live" bash "$bin/nexora-firmware" 2>/dev/null'

# --- laptop
export NEXORA_POWER_SUPPLY_ROOT="$work/power" NEXORA_CHASSIS="$work/chassis"
supply() { mkdir -p "$NEXORA_POWER_SUPPLY_ROOT/$1"; local pair; for pair in "${@:2}"; do echo "${pair#*=}" >"$NEXORA_POWER_SUPPLY_ROOT/$1/${pair%%=*}"; done; }
machine() { rm -rf "$NEXORA_POWER_SUPPLY_ROOT"; mkdir -p "$NEXORA_POWER_SUPPLY_ROOT"; echo "$1" >"$NEXORA_CHASSIS"; }
kind() { [[ "$(bash "$bin/nexora-laptop" --status)" == "$1" ]]; }
machine 3; check 'laptop: a tower is a desktop' 'kind desktop'
supply mouse type=Battery scope=Device status=Discharging
check 'laptop: a wireless mouse is not a laptop battery' 'kind desktop'
rm -f "$NEXORA_CHASSIS"; check 'laptop: unknown case' 'kind desktop'
machine 10; supply AC type=Mains online=1; supply BAT0 type=Battery status=Charging capacity=80 energy_full=40 energy_full_design=50
check 'laptop: on the charger' 'kind laptop-ac'
check 'laptop: battery wear' 'bash "$bin/nexora-laptop" | grep -q "neuf : 80 %"'
supply AC online=0; supply BAT0 status=Discharging; check 'laptop: on battery' 'kind laptop-battery'
machine 3; supply BAT1 type=Battery status=Discharging; check 'laptop: wrong case type, battery decides' 'kind laptop-battery'
supply ucsi type=USB online=1; check 'laptop: charged over USB-C' 'kind laptop-ac'
printf '#!/usr/bin/env bash\nprintf "nexora %%s\\n" "$*" >>"$LOG"\n' >"$stubs/nexora"; chmod +x "$stubs/nexora"
: >"$LOG"; bash "$bin/nexora-performance" auto >/dev/null; check 'laptop: balanced on USB-C power' 'grep -q "performance balanced" "$LOG"'
supply ucsi online=0; : >"$LOG"; bash "$bin/nexora-performance" auto >/dev/null; check 'laptop: power saver on battery without a mains entry' 'grep -q "performance power-saver" "$LOG"'
mkdir -p "$work/runtime"; export RUNTIME_DIRECTORY="$work/runtime"; bash "$bin/nexora-performance" auto >/dev/null; : >"$LOG"; bash "$bin/nexora-performance" auto >/dev/null
check 'laptop: the chosen profile stays while the power source is the same' '! grep -q "performance power-saver" "$LOG"'
supply ucsi online=1; bash "$bin/nexora-performance" auto >/dev/null; unset RUNTIME_DIRECTORY
check 'laptop: a new power source changes the profile' 'grep -q "performance balanced" "$LOG"'
rm -f "$stubs/nexora"; unset NEXORA_POWER_SUPPLY_ROOT NEXORA_CHASSIS

# --- firewall
export NEXORA_PORTS="$work/etc/firewall.ports"
fw() { bash "$bin/nexora-firewall" "$@"; }
check 'firewall: incoming is dropped by default' 'fw rules | grep >/dev/null "policy drop"'
fw allow 22/tcp >/dev/null; fw allow 1714-1764/udp >/dev/null; fw allow 22/tcp >/dev/null
check 'firewall: ports are opened once' '[[ "$(fw rules | grep -c "tcp dport 22 accept")" == 1 ]] && fw rules | grep >/dev/null "udp dport 1714-1764 accept"'
fw deny 22/tcp >/dev/null
check 'firewall: ports are closed again' '! fw rules | grep >/dev/null "dport 22 "'
check 'firewall: a port inside an open range is not reported closed' '! fw deny 1720/udp 2>/dev/null && fw deny 1720/tcp >/dev/null'
fw allow 022/tcp >/dev/null
fw allow kdeconnect >/dev/null
check 'firewall: the phone gets both ranges, once' '[[ "$(fw rules | grep -c "dport 1714-1764 accept")" == 2 ]] && fw rules | grep >/dev/null "tcp dport 1714-1764 accept"'
fw deny kdeconnect >/dev/null
check 'firewall: the phone is blocked again, the rest stays' '! fw rules | grep >/dev/null 1714 && fw rules | grep >/dev/null "tcp dport 22 accept"'
check 'firewall: leading zeros are not octal' 'fw rules | grep >/dev/null "tcp dport 22 accept"'
for bad in 0/tcp 70000/tcp 20-10/udp 22 '22/tcp accept' '22/tcp;' ''; do
    check "firewall: refuses '$bad'" '! fw allow "$bad" 2>/dev/null'
done
echo '22/tcp accept } evil' >>"$NEXORA_PORTS"
check 'firewall: a damaged line never reaches the rules' '! fw rules 2>/dev/null | grep >/dev/null evil'

# --- language
export NEXORA_ETC="$work/etc"
: >"$NEXORA_ETC/locale.gen"; : >"$LOG"
XDG_SESSION_TYPE=tty bash "$bin/nexora-language" fr >/dev/null
XDG_SESSION_TYPE=tty bash "$bin/nexora-language" fr >/dev/null
check 'language: locale is generated once' '[[ "$(grep -c "^fr_FR.UTF-8 UTF-8$" "$NEXORA_ETC/locale.gen")" == 1 ]]'
check 'language: AZERTY keyboard' 'grep -q "set-x11-keymap fr pc105" "$LOG" && grep -q "set-keymap fr-latin1" "$LOG"'
echo 'root=/dev/mapper/x rd.luks.name=1=x' >"$work/cmdline"; : >"$LOG"
NEXORA_CMDLINE="$work/cmdline" XDG_SESSION_TYPE=tty bash "$bin/nexora-language" fr >/dev/null
check 'language: an encrypted disk keeps its boot keyboard' 'grep -q "set-x11-keymap fr" "$LOG" && ! grep -q "set-keymap" "$LOG"'
printf '#!/usr/bin/env bash\nprintf "kwriteconfig6 %%s\\n" "$*" >>"$LOG"\n' >"$stubs/kwriteconfig6"; chmod +x "$stubs/kwriteconfig6"; : >"$LOG"
XDG_SESSION_TYPE=wayland bash "$bin/nexora-language" --keyboard fr >/dev/null
check 'language: Plasma is told about AZERTY' '[[ "$(grep -c "^kwriteconfig6 --notify" "$LOG")" == 3 ]] && grep -q "LayoutList fr$" "$LOG" && ! grep -q "set-locale" "$LOG"'
check 'language: unknown code refused' '! bash "$bin/nexora-language" "xx" 2>/dev/null'
check 'language: every entry is complete' '[[ "$(bash "$bin/nexora-language" --list | awk -F"\t" "NF == 2 && \$2 != \"\"" | wc -l)" == 11 ]]'

# --- questions of the installer
printf '#!/usr/bin/env bash\nprintf "arch-chroot %%s\\n" "$*" >>"$LOG"\n' >"$stubs/arch-chroot"
chmod +x "$stubs/arch-chroot"
root="$work/target"
new_target() {
    rm -rf -- "$root"; mkdir -p "$root"/etc "$root"/usr/share/zoneinfo/{Europe,America}
    touch "$root"/usr/share/zoneinfo/{UTC,Europe/Paris,Europe/Berlin,America/New_York,America/Montreal}
    echo 'LANG=en_US.UTF-8' >"$root/etc/locale.conf"; echo 'KEYMAP=us' >"$root/etc/vconsole.conf"
    echo 'FONT=lat9w-16' >>"$root/etc/vconsole.conf"; echo nexora >"$root/etc/hostname"
}
# configure EDITION KEYMAP ANSWER...
configure() {
    local edition="$1" keymap="$2"; shift 2
    printf '%s\n' "$@" | NEXORA_LANGUAGE_TOOL="$bin/nexora-language" bash "$bin/../lib/nexora/configure-target" "$root" "$edition" "$keymap" >"$work/questions" 2>&1
}
new_target; configure lite us 1 1 o montreal mon-pc
check 'installer: language' 'grep -qx "LANG=fr_FR.UTF-8" "$root/etc/locale.conf" && grep -qx "fr_FR.UTF-8 UTF-8" "$root/etc/locale.gen" && grep -q "locale-gen" "$LOG"'
check 'installer: keyboard' 'grep -qx "KEYMAP=fr-latin1" "$root/etc/vconsole.conf" && [[ "$(grep -c KEYMAP "$root/etc/vconsole.conf")" == 1 ]] && grep -q "XkbLayout\" \"fr\"" "$root/etc/X11/xorg.conf.d/00-keyboard.conf"'
check 'installer: other console settings are kept' 'grep -qx "FONT=lat9w-16" "$root/etc/vconsole.conf"'
check 'installer: time zone and computer name' 'grep -q "America/Montreal | mon-pc" "$work/questions" && [[ "$(cat "$root/etc/hostname")" == mon-pc ]]'
check 'installer: warns when the keyboard changes' 'grep -q "mots de passe ont" "$work/questions"'
new_target; configure lite us 1 1 "" "" "" ""
check 'installer: refusing the change keeps the keyboard' 'grep -qx "KEYMAP=us" "$root/etc/vconsole.conf" && grep -qx "LANG=fr_FR.UTF-8" "$root/etc/locale.conf"'
check 'installer: the time zone follows the language' 'grep -q "Europe/Paris | nexora" "$work/questions"'
new_target; configure lite us 99 abc 8 5 'Pa;ris' Nowhere berlin 'bad name!' '-x' pc2
check 'installer: wrong answers are asked again' 'grep -qx "LANG=de_DE.UTF-8" "$root/etc/locale.conf" && grep -q "Europe/Berlin | pc2" "$work/questions"'
new_target; configure lite us
check 'installer: Enter everywhere keeps the choices of archinstall' 'grep -qx "LANG=en_US.UTF-8" "$root/etc/locale.conf" && grep -qx "KEYMAP=us" "$root/etc/vconsole.conf" && [[ "$(cat "$root/etc/hostname")" == nexora ]]'
new_target; echo 'root UUID=1 none' >"$root/etc/crypttab"; configure full us 1 1 o "" ""
check 'installer: an encrypted disk keeps its boot keyboard' 'grep -qx "KEYMAP=us" "$root/etc/vconsole.conf" && grep -q "\"fr\"" "$root/etc/X11/xorg.conf.d/00-keyboard.conf"'
check 'installer: Plasma gets the keyboard' 'grep -qx "LayoutList=fr" "$root/etc/xdg/kxkbrc"'

# --- update
: >"$LOG"; bash "$bin/nexora-update" >/dev/null
check 'update: snapshot comes before the update' '[[ "$(grep -nm1 "^timeshift --create" "$LOG" | cut -d: -f1)" -lt "$(grep -nm1 "^pacman -Syu" "$LOG" | cut -d: -f1)" ]]'
: >"$LOG"
check 'update: stops when the snapshot fails and the user says no' '! STUB_TIMESHIFT_FAIL=1 bash "$bin/nexora-update" <<<n >/dev/null 2>&1 && ! grep -q "^pacman" "$LOG"'
check 'update: refused on the live image' '! NEXORA_LIVE_MARKER="$work/live" bash "$bin/nexora-update" 2>/dev/null'
printf '#!/usr/bin/env bash\n[[ -z "${STUB_UPDATES:-}" ]] || echo "$STUB_UPDATES"\nexit "${STUB_CHECK:-0}"\n' >"$stubs/checkupdates"
printf '#!/usr/bin/env bash\necho "GENERAL.METERED:${STUB_METERED:-no}"\n' >"$stubs/nmcli"
printf '#!/usr/bin/env bash\nprintf "notify %%s\\n" "$*" >>"$LOG"\n' >"$stubs/notify-send"
chmod +x "$stubs"/{checkupdates,nmcli,notify-send}
export NEXORA_NOTIFY_DELAY=0
: >"$LOG"
check 'update: --check lists the updates and installs nothing' '[[ "$(STUB_UPDATES="nexora 1 -> 2" bash "$bin/nexora-update" --check)" == "nexora 1 -> 2" && ! -s "$LOG" ]]'
check 'update: --check when there is nothing' 'STUB_CHECK=2 bash "$bin/nexora-update" --check | grep -q "à jour"'
check 'update: --check without Internet says so' '! STUB_CHECK=1 bash "$bin/nexora-update" --check 2>/dev/null'
STUB_UPDATES=$'a 1 -> 2\nb 1 -> 2' bash "$bin/nexora-update" --notify
check 'update: the user is told how many' 'grep "^notify" "$LOG" | grep -q "2 paquet" && ! grep -q "^pacman" "$LOG"'
: >"$LOG"; STUB_CHECK=2 bash "$bin/nexora-update" --notify; STUB_METERED=yes STUB_UPDATES='a 1 -> 2' bash "$bin/nexora-update" --notify
STUB_UPDATES='a 1 -> 2' NEXORA_LIVE_MARKER="$work/live" bash "$bin/nexora-update" --notify
check 'update: silent when up to date, on a phone connection and on the live image' '[[ ! -s "$LOG" ]]'
check 'repository: nothing is added before one is published' '! NEXORA_REPO_DATA="$work/none" bash "$bin/nexora-repo" 2>/dev/null'

# --- boot screen
splash() { NEXORA_ROOT="$root" bash "$bin/nexora-splash" "$@"; }
hooks() { bash -c 'source "$1"; for f in "$2"/*.conf; do source "$f"; done; echo "${HOOKS[*]}"' _ "$root/etc/mkinitcpio.conf" "$root/etc/mkinitcpio.conf.d"; }
root="$work/splash"
mkdir -p "$root"/{etc/default,etc/kernel,boot/loader/entries,boot/limine,usr/lib/plymouth,usr/share/plymouth/themes/nexora}
check 'splash: refused without Plymouth' '! splash on 2>/dev/null && [[ ! -e "$root/etc/mkinitcpio.conf.d/zz-nexora-splash.conf" ]]'
touch "$root/usr/lib/plymouth/two-step.so" "$root/usr/share/plymouth/themes/nexora/nexora.plymouth"
echo 'HOOKS=(base systemd autodetect sd-encrypt filesystems)' >"$root/etc/mkinitcpio.conf"
printf 'GRUB_CMDLINE_LINUX_DEFAULT="loglevel=3 quiet"\nGRUB_CMDLINE_LINUX="rd.luks.name=1=root"\nGRUB_DISABLE_RECOVERY=true\n' >"$root/etc/default/grub"
printf 'title a\noptions root=UUID=1 rw\n' >"$root/boot/loader/entries/a.conf"
printf 'root=UUID=1 rw\n' >"$root/etc/kernel/cmdline"
printf '/a\n    protocol: linux\n    cmdline: root=UUID=1 rw\n' >"$root/boot/limine/limine.conf"
cp -r "$root" "$work/before"
splash on >/dev/null; splash on >/dev/null
check 'splash: shown before the disk password' '[[ "$(hooks)" == "base systemd plymouth autodetect sd-encrypt filesystems" ]]'
check 'splash: GRUB, added once' 'grep -qx "GRUB_CMDLINE_LINUX_DEFAULT=\"loglevel=3 quiet splash\"" "$root/etc/default/grub" && grep -qx "GRUB_CMDLINE_LINUX=\"rd.luks.name=1=root\"" "$root/etc/default/grub"'
check 'splash: GRUB keeps entries without it' 'grep -qx "GRUB_DISABLE_RECOVERY=false" "$root/etc/default/grub" && grep -qx "GRUB_CMDLINE_LINUX_RECOVERY=\"plymouth.enable=0 nomodeset\"" "$root/etc/default/grub"'
check 'splash: the other boot loaders' 'grep -qx "options root=UUID=1 rw splash" "$root/boot/loader/entries/a.conf" && grep -qx "root=UUID=1 rw splash" "$root/etc/kernel/cmdline" && grep -qx "    cmdline: root=UUID=1 rw splash" "$root/boot/limine/limine.conf"'
echo 'HOOKS=(base udev plymouth encrypt)' >"$root/etc/mkinitcpio.conf"
check 'splash: never twice' '[[ "$(hooks)" == "base udev plymouth encrypt" ]]'
cp "$work/before/etc/mkinitcpio.conf" "$root/etc/mkinitcpio.conf"
splash off >/dev/null
check 'splash: off puts everything back' 'diff -r -x plymouthd.conf -x plymouth -x mkinitcpio.conf.d "$work/before" "$root" && [[ ! -e "$root/etc/mkinitcpio.conf.d/zz-nexora-splash.conf" ]]'

# --- AppArmor
armor() { NEXORA_ROOT="$root" bash "$bin/nexora-apparmor" "$@"; }
root="$work/before"; cp -r "$root" "$work/untouched"; mkdir -p "$root/etc/apparmor.d"; touch "$root/etc/apparmor.d/openvpn"
list=lsm=landlock,lockdown,yama,integrity,apparmor,bpf
armor on >/dev/null; armor on >/dev/null
check 'apparmor: GRUB, added once' 'grep -qx "GRUB_CMDLINE_LINUX_DEFAULT=\"loglevel=3 quiet $list\"" "$root/etc/default/grub" && grep -qx "GRUB_CMDLINE_LINUX=\"rd.luks.name=1=root\"" "$root/etc/default/grub"'
check 'apparmor: the other boot loaders' 'grep -qx "options root=UUID=1 rw $list" "$root/boot/loader/entries/a.conf" && grep -qx "root=UUID=1 rw $list" "$root/etc/kernel/cmdline" && grep -qx "    cmdline: root=UUID=1 rw $list" "$root/boot/limine/limine.conf"'
check 'apparmor: OpenVPN is only watched' '[[ -e "$root/etc/apparmor.d/force-complain/openvpn" ]]'
armor off >/dev/null; rm -r "$root/etc/apparmor.d"
check 'apparmor: off puts everything back' 'diff -r "$work/untouched" "$root"'
sed -i 's/quiet/quiet lsm=yama,bpf/' "$root/etc/default/grub"; cp "$root/etc/default/grub" "$work/own"
check 'apparmor: a list chosen by hand is kept' '! armor on 2>/dev/null && cmp "$work/own" "$root/etc/default/grub"'
check 'apparmor: no boot menu found, nothing is claimed' '! NEXORA_ROOT="$work/none" bash "$bin/nexora-apparmor" on 2>/dev/null'

exit "$failed"
