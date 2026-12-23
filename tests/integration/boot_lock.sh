# Runs inside the virtual machine started by boot_vm.py, twice: it turns the VPN
# lock on, restarts the PC, and looks whether Internet is still closed. The file
# below is how it knows which of the two starts this is.
exec >/dev/ttyS0 2>&1
say() { printf 'PROBE %s\n' "$*"; }
mark=/var/lib/nexora-lock-test
printf '\n\n'
for _ in {1..90}; do [[ -n "$(ip -4 route show default)" ]] && break; sleep 1; done
sleep 5
attempts() {
    local page=0 name=0 echo=0
    curl -s -o /dev/null -m 6 https://archlinux.org/ && page=1
    curl -s -o /dev/null -m 4 http://1.1.1.1/ && page=1
    curl -s -o /dev/null -m 4 'http://[2606:4700:4700::1111]/' && page=1
    timeout 6 getent ahostsv4 archlinux.org >/dev/null && name=1
    ping -c 1 -W 2 1.1.1.1 >/dev/null 2>&1 && echo=1
    printf 'page=%s name=%s ping=%s' "$page" "$name" "$echo"
}
if [[ ! -e "$mark" ]]; then
    say "lock-before $(attempts)"
    umask 077
    # Nobody answers at this address (it is reserved for examples): the VPN stays
    # down, which is exactly when a lock has to hold.
    printf '[Interface]\nPrivateKey = %s\nAddress = 10.66.0.2/32\nDNS = 10.66.0.1\n\n[Peer]\nPublicKey = %s\nEndpoint = 203.0.113.9:51820\nAllowedIPs = 0.0.0.0/0, ::/0\nPersistentKeepalive = 5\n' \
        "$(wg genkey)" "$(wg genkey | wg pubkey)" >/run/test.conf
    nexora-vpn import /run/test.conf --name essai
    nexora-vpn auto essai on
    nexora-vpn protect on; say "lock-on $?"
    touch "$mark"; sync
    nexora-security status --machine | sed 's/^/PROBE security /'
    nexora-security apparmor on; say "armor-on $?"
    say locked
    sleep 5
    say "lock-same-boot $(attempts)"
    systemctl reboot
else
    say "lock-unit $(systemctl is-active nexora-vpn-lock.service) network $(systemctl is-active NetworkManager.service)"
    say "lock-status $(nexora-vpn status --machine | tr '\n' ' ')"
    say "lock-after-reboot $(attempts)"
    sleep 20
    nexora-vpn protect off; say "lock-off $?"
    say "armor $(cat /sys/module/apparmor/parameters/enabled) $(grep -c '(enforce)' /sys/kernel/security/apparmor/profiles) enforced"
    say "armor-status $(nexora-security status --machine | awk -F'\t' '$1 == "apparmor" { print $2 }')"
    say "armor-failed $(systemctl --failed --plain --no-legend | awk '{ print $1 }' | tr '\n' ' ')"
    say "armor-screen $(systemctl is-active display-manager.service)"
    journalctl -b -o cat -g 'apparmor="DENIED"' | cut -c1-240 | sort | uniq -c | head -n 20 | sed 's/^/PROBE armor-denied /'
    # A program that is only allowed to start: the refusal is a real one.
    cp /usr/bin/cat /usr/local/bin/nx-cat
    printf 'profile nx-cat /usr/local/bin/nx-cat {\n  /usr/local/bin/nx-cat mr,\n  /usr/lib/** mr,\n  /etc/ld.so.cache r,\n}\n' | apparmor_parser -r
    nx-cat /etc/hostname; nx-cat /etc/hostname; sleep 2
    say "armor-alert $(nexora-security alerts | grep -c 'nx-cat')"
    say lock-finished
    systemctl poweroff
fi
