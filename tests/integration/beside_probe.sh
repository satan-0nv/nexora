# Runs inside the PC of beside_vm.py, once per start.
exec >/dev/ttyS0 2>&1
chapter=@CHAPTER@
check() {
    if (eval "$2") >/run/check.log 2>&1; then echo "ok   $chapter: $1"
    else echo "FAIL $chapter: $1"; tail -n 14 /run/check.log | cut -c1-300; fi
}
until_true() { local end=$((SECONDS + $1)); while (( SECONDS < end )); do eval "$2" && return; sleep 0.3; done; return 1; }
end() { echo "CHAPTER DONE"; sync; systemctl reboot; }

status() { nexora-snapshots --plain status | sed -n "s/^$1=//p"; }
ids() { nexora-snapshots --plain list | cut -f1; }
# The volumes as nobody sees them usually.
top() { mkdir -p /run/top; mountpoint -q /run/top || mount -o subvolid=5 "$(findmnt -nro SOURCE --nofsroot /)" /run/top; }
daily() { [[ "$(status mode)" == normal && "$(findmnt -nro FSROOT /)" == /@ ]]; }
cleaned() { until_true 90 '[[ ! -e /boot/nexora/tidy ]]' && top && ! ls -d /run/top/@nexora-* /boot/nexora/next; }
healthy() { [[ -d "/usr/lib/modules/$(uname -r)" && -z "$(pacman -Qkq 2>/dev/null | head -n 5)" ]]; }
letter=/home/sam/Documents/letter

echo "CHAPTER $chapter $(uname -r)"
systemctl is-system-running --wait --quiet
case "$chapter" in
first)
    check 'the system is in its volume' 'daily'
    check 'no service failed' 'systemctl --failed --plain --no-legend; [[ -z "$(systemctl --failed --plain --no-legend)" ]]'
    check 'no state yet, and everybody may look' '[[ -z "$(ids)" ]] && runuser -u sam -- nexora-snapshots status'
    check 'nobody changes anything without the rights' '! runuser -u sam -- nexora-snapshots create'
    check 'the clock is shared with Windows' '[[ "$(timedatectl show -p LocalRTC --value)" == yes ]]'
    mkdir -p "${letter%/*}"; echo one >"$letter"; echo one >/etc/story
    nm-online -q -t 60; until_true 60 'getent hosts archlinux.org >/dev/null'
    check 'a program gets installed' 'pacman -Sy --noconfirm tree && tree --version'
    check 'a state was kept just before' 'nexora-snapshots --plain list; nexora-snapshots --plain list | awk -F"\t" "\$3 == 1 && \$4 == 1 && \$6 ~ /tree/" | grep .'
    check 'GRUB understands the menu' 'grub-script-check /boot/grub/nexora-snapshots.cfg && grub-script-check /boot/grub/grub.cfg'
    cat /boot/grub/nexora-snapshots.cfg
    echo two >"$letter"; echo two >/etc/story
    echo "CHAPTER DONE"
    # An update that could not go worse, and then the power goes away.
    rm -rf /usr/lib/modules /usr/lib/systemd/systemd; echo broken >/boot/vmlinuz-linux; sync
    echo b >/proc/sysrq-trigger ;;
trial)
    check 'the PC is on the state' 'nexora-snapshots status; [[ "$(status mode)" == trial && "$(status state)" == "$(ids)" ]]'
    check 'the system is the one from before' '[[ "$(cat /etc/story)" == one ]] && ! command -v tree && healthy'
    check 'the documents are those of today' '[[ "$(cat "$letter")" == two ]]'
    check 'no service failed' 'systemctl --failed --plain --no-legend; [[ -z "$(systemctl --failed --plain --no-legend)" ]]'
    check 'no old lock of pacman' '[[ ! -e /var/lib/pacman/db.lck ]]'
    check 'no change of programs during a trial' '! pacman -S --noconfirm tree && ! command -v tree'
    check 'the boot menu cannot be made from here' 'old="$(sha256sum </boot/grub/grub.cfg)"; ! grub-mkconfig -o /boot/grub/grub.cfg && [[ "$(sha256sum </boot/grub/grub.cfg)" == "$old" ]]'
    # Somebody who keeps a trial also keeps what they did in it.
    echo three >/etc/trial-mark
    check 'keep it' 'nexora-snapshots keep'
    check 'only once' '[[ "$(status mode)" == replaced ]] && ! nexora-snapshots keep'
    end ;;
kept)
    check 'what was broken is gone, what was in the way too' 'cleaned'
    check 'the PC starts on it every day' 'daily && [[ "$(cat /etc/story) $(cat /etc/trial-mark)" == "one three" ]] && healthy'
    check 'the documents are still those of today' '[[ "$(cat "$letter")" == two ]]'
    check 'the system from before is a state too' 'nexora-snapshots list; [[ "$(ids | wc -l)" == 2 ]] && top && [[ "$(cat "/run/top/@snapshots/$(ids | head -n1)/system/etc/story")" == two ]]'
    check 'the copy for trials is new again' '[[ ! -e "/run/top/@snapshots/$(ids | tail -n1)/trial/etc/trial-mark" ]]'
    check 'one more, by hand' 'nexora-snapshots create "avant le noyau de secours"'
    state="$(ids | head -n1)"
    nm-online -q -t 60; until_true 60 'getent hosts archlinux.org >/dev/null'
    check 'another kernel' 'pacman -S --noconfirm linux-lts && grub-mkconfig -o /boot/grub/grub.cfg && grep vmlinuz-linux-lts /boot/grub/grub.cfg'
    check 'back to before it' 'nexora-snapshots back "$state"'
    check 'until the restart, no change of programs' '[[ "$(status mode)" == replaced ]] && ! pacman -S --noconfirm tree'
    end ;;
kernel)
    check 'cleaned up' 'cleaned'
    check 'the other kernel left, with its images and its entry' 'daily && healthy && ls /boot; ! ls /boot/*linux-lts* && ! grep vmlinuz-linux-lts /boot/grub/grub.cfg'
    check 'a container in a volume' 'mkdir -p /var/lib/machines && btrfs subvolume create /var/lib/machines/box && echo box >/var/lib/machines/box/file'
    check 'back to the oldest state' 'nexora-snapshots back "$(ids | tail -n1)"'
    end ;;
volumes)
    check 'cleaned up' 'cleaned'
    check 'the volumes of containers came along' 'daily && healthy && [[ "$(cat /var/lib/machines/box/file)" == box ]] && btrfs subvolume show /var/lib/machines/box'
    echo here >/etc/still-here; sync
    nexora-snapshots back "$(ids | head -n1)" &
    until_true 120 '[[ -e /boot/nexora/next/vmlinuz-linux ]]'; sleep 3
    ls -la /boot/nexora/next
    echo "CUT NOW"; sleep 100 ;;
cut)
    check 'after a power cut in the middle, nothing has changed' 'daily && healthy && [[ "$(cat /etc/still-here)" == here && "$(cat /var/lib/machines/box/file)" == box ]]'
    check 'and the next start has cleaned up' 'cleaned'
    count="$(ids | wc -l)" last="$(ids | tail -n1)"
    check 'a state can be deleted' 'nexora-snapshots delete "$last" && [[ "$(ids | wc -l)" == $((count - 1)) && ! -e "/run/top/@snapshots/$last" ]] && ! grep "$last" /boot/grub/nexora-snapshots.cfg'
    check 'only names of states are accepted' '! nexora-snapshots delete ../../home && ! nexora-snapshots back "" && ! nexora-snapshots delete "$last"'
    check 'no kernel that nobody needs' 'for hash in $(ls /boot/nexora); do grep -r "$hash" /boot/grub/nexora-snapshots.cfg || exit 1; done; df -h /boot'
    check 'Windows at the next start' 'grub-reboot nexora-windows-1'
    end ;;
after)
    check 'back in NEXORA' 'daily'
    end ;;
esac
