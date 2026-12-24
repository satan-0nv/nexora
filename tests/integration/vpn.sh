# Tries the VPN for real, with nothing leaving the machine. A second network
# plays the Internet provider, a website, a printer and the VPN server, and
# tcpdump listens to everything that the "PC" sends to it.
set -uo pipefail
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
part="${1:?wireguard or openvpn}"
shots="${2:-/tmp/shots}"
mkdir -p "$shots"
failed=0
# A test that hangs counts as failed after 70 seconds instead of blocking all.
check() {
    local begin=$SECONDS main guard code
    (eval "$2") >/tmp/check.log 2>&1 & main=$!
    (sleep 70; echo "too long"; kill "$main") >>/tmp/check.log 2>&1 & guard=$!
    wait "$main" 2>/dev/null; code=$?
    pkill -P "$guard" 2>/dev/null; kill "$guard" 2>/dev/null; wait "$guard" 2>/dev/null
    if (( code == 0 )); then echo "ok   vpn: $1 ($((SECONDS - begin)) s)"
    else echo "FAIL vpn: $1 ($((SECONDS - begin)) s)"; tail -n 6 /tmp/check.log | cut -c1-300; failed=1; fi
}

echo "::group::Packages"
sed -i '/^NoExtract/d' /etc/pacman.conf
pacman -Syu --noconfirm --needed base-devel meson gtk3 vte3 clang libbpf networkmanager networkmanager-openvpn openvpn wireguard-tools nftables iproute2 \
    dnsmasq tcpdump openssl dbus polkit curl python xorg-server-xvfb xdotool imagemagick adwaita-icon-theme ttf-dejavu ttf-jetbrains-mono >/dev/null || exit 1
useradd -m builder
cp -r "$src" /home/builder/src && chown -R builder: /home/builder/src
runuser -u builder -- bash -c 'cd /home/builder/src/packaging/apps && PKGDEST=/tmp makepkg --force --nodeps' || exit 1
pacman -U --noconfirm /tmp/nexora-apps-*.pkg.tar.zst >/dev/null || exit 1
echo "::endgroup::"

work="$(mktemp -d)"; cd "$work" || exit 1
# Cut from the real Internet, so a leak can only go to our fake one.
ip link set eth0 down
umount /etc/resolv.conf 2>/dev/null; rm -f /etc/resolv.conf
mount -o remount,ro /sys
ip netns add net
ip link add lan0 type veth peer name lan1 netns net
n() { ip netns exec net "$@"; }
n sysctl -qw net.ipv4.ip_forward=1 net.ipv6.conf.all.forwarding=1 net.ipv6.conf.all.accept_dad=0
n ip link set lo up; n ip link set lan1 up
for address in 192.168.77.1/24 192.168.78.1/24 2001:db8:77::1/64 2001:db8:78::1/64; do n ip address add "$address" dev lan1; done
for address in 203.0.113.1/32 203.0.113.2/32 198.51.100.10/32 2001:db8:100::10/128; do n ip address add "$address" dev lo; done
mkdir site; echo "bonjour" >site/index.html
n python -m http.server 80 --bind 198.51.100.10 -d site >/dev/null 2>&1 &
n python -m http.server 80 --bind 2001:db8:100::10 -d site >/dev/null 2>&1 &
n python -m http.server 8080 --bind 192.168.77.1 -d site >/dev/null 2>&1 &
names=(--address=/site.test/198.51.100.10 --address=/vpn.test/203.0.113.1 --address=/ovpn.test/203.0.113.2)
n dnsmasq --conf-file=/dev/null --pid-file= --no-daemon --no-resolv --no-hosts --bind-interfaces --listen-address=192.168.77.1,192.168.78.1 --except-interface=lo --log-queries "${names[@]}" >isp.log 2>&1 &

umask 077
for name in server client; do wg genkey >$name.key; wg pubkey <$name.key >$name.pub; done
umask 022
start_wireguard() {
    n ip link add wgs0 type wireguard
    n wg set wgs0 listen-port 51820 private-key server.key peer "$(<client.pub)" allowed-ips 10.66.0.2/32,fd66::2/128
    n ip address add 10.66.0.1/24 dev wgs0; n ip address add fd66::1/64 dev wgs0; n ip link set wgs0 up
    n dnsmasq --conf-file=/dev/null --pid-file= --no-daemon --no-resolv --no-hosts --bind-interfaces --listen-address=10.66.0.1 --except-interface=lo --log-queries "${names[@]}" >>vpn.log 2>&1 &
    wg_dns=$!
}
stop_wireguard() { pkill -P "$wg_dns" 2>/dev/null; kill "$wg_dns" 2>/dev/null; n ip link del wgs0; }
start_wireguard
config() {
    # PostUp is the trap: if this file appears, we have run a command from a profile.
    printf '[Interface]\nPrivateKey = %s\nAddress = 10.66.0.2/32%s\nDNS = 10.66.0.1\nPostUp = touch /tmp/pwned\n\n[Peer]\nPublicKey = %s\nEndpoint = %s\nAllowedIPs = 0.0.0.0/0%s\nPersistentKeepalive = 5\n' \
        "$(<client.key)" "$2" "$(<server.pub)" "$1" "$3"
}
config vpn.test:51820 "" "" >maison.conf
config vpn.test:51820 ", fd66::2/128" ", ::/0" >complet.conf
config 203.0.113.9:51820 "" "" >mort.conf

mkdir -p /run/dbus /etc/NetworkManager/conf.d
dbus-daemon --system --fork
printf '[main]\nauth-polkit=false\nplugins=keyfile\n[keyfile]\nunmanaged-devices=interface-name:eth0\n[connectivity]\nenabled=false\n[logging]\nlevel=INFO\n' >/etc/NetworkManager/conf.d/test.conf
start_nm() {
    NetworkManager --no-daemon >>nm.log 2>&1 & nm=$!
    for _ in {1..60}; do nmcli -t general status >/dev/null 2>&1 && break; sleep 0.25; done
}
start_nm
nmcli device set lan0 managed yes
network() {
    nmcli connection add type ethernet ifname lan0 con-name "$1" autoconnect "$3" ipv4.method manual ipv4.addresses "192.168.$2.2/24" ipv4.gateway "192.168.$2.1" ipv4.dns "192.168.$2.1" \
        ipv6.method manual ipv6.addresses "2001:db8:$2::2/64" ipv6.gateway "2001:db8:$2::1" >/dev/null
}
network box 77 yes; network ailleurs 78 no
nmcli --wait 20 connection up box >/dev/null
sleep 1

site() { curl -s -m "${2:-4}" "http://$1/" | grep -q bonjour; }
four=198.51.100.10 six='[2001:db8:100::10]'
asked() { getent ahostsv4 "$1" >/dev/null; }
count() { grep -c "query" "$1"; }
# What a locked PC may still send: joining the network, and the VPN servers.
allowed='not arp and not igmp and not (udp and dst host 203.0.113.1 and dst port 51820) and not (dst host 203.0.113.2 and dst port 1194) and not (icmp6 and ip6[40] >= 133 and ip6[40] <= 137) and not (ip6 and ip6[6] = 0)'
listen() { n tcpdump -i lan1 -Q in -nn -l "$allowed" >"$1" 2>/dev/null & ears=$!; sleep 0.7; }
# tcpdump prints an empty line when it stops, hence the "at least one character".
silence() { sleep 0.7; pkill -P "$ears" 2>/dev/null; kill "$ears" 2>/dev/null; wait "$ears" 2>/dev/null; [[ -e "$1" ]] && ! grep -m 5 . "$1"; }
normal() { site $four && site "$six" && asked site.test; }
try_everything() { site $four 2; site "$six" 2; asked site.test; curl -s -m 2 http://site.test/ >/dev/null; ping -c1 -W1 $four >/dev/null; ping -6 -c1 -W1 2001:db8:100::10 >/dev/null; true; }
is() { [[ "$(nexora-vpn status --machine)" == *"$1"* ]]; }
until_true() { local end=$((SECONDS + $1)); while (( SECONDS < end )); do eval "$2" && return; sleep 0.5; done; return 1; }

check 'the test network works before' 'until_true 20 normal'
listen before; try_everything; sleep 0.5
# Without this one, a deaf detector would make every other test pass.
check 'the leak detector sees normal traffic' '! silence before && [[ "$(grep -c 198.51.100.10 before)" -gt 3 && "$(grep -c "2001:db8:100::10" before)" -gt 3 ]] && grep -F "site.test" before'

test_wireguard() {
echo '[Interface]' >broken.conf; head -c 3000 /dev/urandom >random.conf; : >empty.conf; echo client >broken.ovpn
for file in broken.conf random.conf empty.conf broken.ovpn missing.conf; do check "refuses $file" "! nexora-vpn import $file && [[ -z \"\$(nexora-vpn list --machine)\" ]]"; done
check 'the lock refuses to start without a VPN' '! nexora-vpn protect on && site $four'

nexora-vpn import maison.conf >import.log 2>&1
check 'import a WireGuard file' 'cat import.log; nexora-vpn list | grep -F "maison  (WireGuard, vpn.test:51820)"'
check 'commands of the file are not run' '[[ ! -e /tmp/pwned ]] && grep -i postup import.log && ! grep -r pwned /etc/NetworkManager'
check 'the keys are readable by root only' '[[ "$(stat -c %a:%U /etc/NetworkManager/system-connections/nexora-vpn-*)" == 600:root ]] && ! grep -rF "$(<client.key)" /var/lib/nexora-vpn import.log nm.log && [[ -z "$(ls -d /run/nexora-vpn-* 2>/dev/null)" ]]'
check 'a user can see the list, not the keys' 'runuser -u builder -- nexora-vpn list | grep maison && ! runuser -u builder -- cat /etc/NetworkManager/system-connections/nexora-vpn-*'

isp=$(count isp.log)
check 'connect' 'nexora-vpn up maison && is state=on'
isp=$(count isp.log)
listen on4; site $four; on=$?; asked site.test; sleep 0.3
check 'IPv4 and DNS go through the tunnel only' '(( on == 0 )) && silence on4'
check 'names are asked to the DNS of the VPN' 'grep -q "query.*site.test" vpn.log && [[ "$(count isp.log)" == "$isp" ]]'
check 'the missing IPv6 is reported as a leak' 'nexora-vpn check | tee /dev/stderr | grep "IPv6 : FUITE"; [[ "${PIPESTATUS[0]}" == 6 ]]'
check 'disconnect, and the DNS come back' 'nexora-vpn down && ! grep 10.66.0.1 /etc/resolv.conf && grep 192.168.77.1 /etc/resolv.conf && site $four && site "$six"'
check 'connect again' 'nexora-vpn up maison && site $four && nexora-vpn down'
nexora-vpn import complet.conf --name "Tout protégé" >/dev/null
nexora-vpn up "Tout protégé" >/dev/null; listen on6; site $four; a=$?; site "$six"; b=$?
check 'a full profile also carries IPv6' '(( a == 0 && b == 0 )) && silence on6 && nexora-vpn check'
nexora-vpn down >/dev/null
nexora-vpn import mort.conf >/dev/null
check 'a dead server is an error, and Internet comes back' 'nexora-vpn up mort; [[ $? == 4 ]] && is state=off && site $four'
nexora-vpn remove mort >/dev/null

check 'turn the lock on' 'nexora-vpn protect on && is lock=1 && systemctl is-enabled nexora-vpn-lock.service'
listen locked; try_everything
check 'locked, not connected: nothing gets out' 'silence locked'
check 'locked: the local network is closed too' '! site 192.168.77.1:8080 2'
nexora-vpn protect on --lan >/dev/null; asked site.test; dns=$?
check 'local network allowed: the printer answers, its DNS and Internet do not' 'site 192.168.77.1:8080 2 && (( dns != 0 )) && ! site $four 2 && ! site "$six" 2'
nexora-vpn protect on >/dev/null
check 'locked: the VPN connects without asking any DNS' 'nexora-vpn up maison && site $four && asked site.test'
listen lockedon; try_everything
check 'locked and connected: only the tunnel gets out' 'silence lockedon && nexora-vpn check'

stop_wireguard; listen lost; try_everything; try_everything
check 'server lost: nothing gets out' 'silence lost && ! site $four 2'
start_wireguard
check 'server back: the tunnel works again' 'until_true 30 "site $four 2"'
# Keeps asking for pages during the change: leaks happen in these few moments.
listen moved; (while sleep 0.2; do curl -s -m 1 http://$four/ >/dev/null; curl -s -m 1 "http://$six/" >/dev/null; done) & noise=$!
nmcli --wait 20 connection up ailleurs >/dev/null; sleep 3; kill $noise; wait $noise 2>/dev/null
check 'another network: nothing gets out' 'silence moved'
check 'another network: the tunnel works again' 'until_true 30 "is state=on && site $four 2" || { nexora-vpn up maison && site $four; }'
listen sleeping; nmcli networking off; sleep 1; nmcli networking on; try_everything
check 'network off then on, as after sleep: nothing gets out' 'silence sleeping'
nmcli --wait 20 connection up box >/dev/null; nexora-vpn up maison >/dev/null
listen manual; nexora-vpn down >/dev/null; try_everything
check 'disconnected by hand: nothing gets out' 'silence manual'

nexora-vpn auto maison on >/dev/null
# A restart, as close as a container gets: no network, no rule, no tunnel left.
# boot_lock.sh does it again with a real one.
kill $nm; wait $nm 2>/dev/null; ip link del nxv0 2>/dev/null; ip address flush dev lan0; nft delete table inet nexora_vpn
listen boot; nexora-vpn protect apply; applied=$?
(while sleep 0.1; do curl -s -m 1 http://$four/ >/dev/null; curl -s -m 1 "http://$six/" >/dev/null; getent ahostsv4 site.test >/dev/null; done) & noise=$!
start_nm; nmcli device set lan0 managed yes; until_true 40 'is state=on'; sleep 1; kill $noise; wait $noise 2>/dev/null
check 'restart with the lock: nothing gets out' '(( applied == 0 )) && silence boot'
check 'restart: the automatic VPN is back' 'until_true 20 "is state=on && site $four 2"'
cp /var/lib/nexora-vpn/*.conf . 2>/dev/null; card="$(grep -l '^name=maison' /var/lib/nexora-vpn/*.conf)"; echo 'garbage' >"$card"
check 'damaged card: the lock stays closed' 'nexora-vpn protect apply; nft list table inet nexora_vpn | grep "policy drop"'
cp "$(basename "$card")" "$card"; nexora-vpn protect apply
check 'turn the lock off' 'nexora-vpn down; nexora-vpn protect off && ! nft list table inet nexora_vpn && site $four && site "$six" && ! systemctl is-enabled nexora-vpn-lock.service'
check 'the server keeps its name in the profile' 'grep -q "endpoint=vpn.test:51820" /etc/NetworkManager/system-connections/nexora-vpn-* && ! grep "endpoint=203" /etc/NetworkManager/system-connections/nexora-vpn-*'
nexora-vpn auto maison off >/dev/null

# --- Several VPNs
config vpn.test:51820 "" "" >un.conf; config 203.0.113.9:51820 "" "" >deux.conf; echo 'nothing useful' >abime.conf
check 'several files at once: the good ones are added, the bad one is named' '! nexora-vpn import un.conf deux.conf abime.conf 2>several.log; cat several.log; grep "2 VPN ajoutés" several.log && grep "abime.conf :" several.log && [[ "$(nexora-vpn list | grep -cE " (un|deux) ")" == 2 ]]'
check 'rename' 'nexora-vpn rename deux "Autre pays" && nexora-vpn list | grep "Autre pays  (WireGuard" && nmcli -g NAME connection show | grep -x "Autre pays" && ! nexora-vpn rename "Autre pays" un'
check 'speed: a server that is there, one that is not' 'nexora-vpn speed | tee /dev/stderr >speed.log; grep -E "^un : [0-9]+ ms" speed.log && grep "^Autre pays : ne répond pas" speed.log'
check 'the fastest server is used, not the dead one' 'nexora-vpn up --fastest | tee /dev/stderr | grep -E "(un|maison|Tout protégé) », à [0-9]+ ms" && is state=on && ! nexora-vpn speed && nexora-vpn down'
nexora-vpn remove un >/dev/null; nexora-vpn remove "Autre pays" >/dev/null

# --- Trusted networks. NetworkManager calls our script; nobody does in a container.
changed() { bash /usr/lib/NetworkManager/dispatcher.d/90-nexora-vpn lan0 up; }
starts_alone() { [[ "$(nmcli -g connection.autoconnect connection show maison)" == "$1" ]]; }
nexora-vpn auto maison on >/dev/null
check 'without a trusted network, NetworkManager starts the VPN alone' 'starts_alone yes'
nexora-vpn up maison >/dev/null
check 'trusted network: the automatic VPN stops' 'nexora-vpn trust on && is state=off && starts_alone no && site $four'
check 'trusted network: it stays off' 'changed; sleep 2; is state=off && nexora-vpn trust --machine | grep trusted=1'
nmcli --wait 20 connection up ailleurs >/dev/null
check 'another network: the VPN starts' 'changed; until_true 30 "is state=on && site $four 2" && nexora-vpn trust --machine | grep trusted=0'
nmcli --wait 20 connection up box >/dev/null
check 'back on the trusted network: the VPN stops' 'changed; until_true 15 "is state=off" && site $four'
nexora-vpn up maison >/dev/null; nexora-vpn protect on >/dev/null; nexora-vpn down >/dev/null
check 'the lock wins over a trusted network' 'changed; until_true 30 "is state=on" && ! nexora-vpn speed'
nexora-vpn protect off >/dev/null
check 'forget the network: back to normal' 'nexora-vpn trust off && starts_alone yes && nexora-vpn trust | grep "pas dans la liste"'
# A Wi-Fi without a password, as NetworkManager would describe it.
mkdir -p fake; cat >fake/nmcli <<'FAKE'
#!/bin/bash
case "$*" in
    *"UUID,TYPE connection show --active") echo "11111111-2222-4333-8444-555555555555:802-11-wireless" ;;
    *"connection.id connection show uuid 1111"*) echo "Gare" ;;
    *"key-mgmt connection show uuid 1111"*) cat "$FAKE_KEY" ;;
    *) exec /usr/bin/nmcli "$@" ;;
esac
FAKE
chmod +x fake/nmcli; : >open; echo wpa-psk >closed
check 'a Wi-Fi without a password is never trusted' '! PATH="$PWD/fake:$PATH" FAKE_KEY=open nexora-vpn trust on 2>wifi.log; cat wifi.log; grep "Gare » est un Wi-Fi sans mot de passe" wifi.log && [[ ! -s /var/lib/nexora-vpn/trusted ]]'
check 'a Wi-Fi with a password can be' 'PATH="$PWD/fake:$PATH" FAKE_KEY=closed nexora-vpn trust on | grep "Gare : de confiance" && nexora-vpn trust remove Gare && [[ ! -s /var/lib/nexora-vpn/trusted ]]'
nexora-vpn auto maison off >/dev/null; nexora-vpn down >/dev/null

# --- What NetworkManager reports
uuid="$(nexora-vpn list --machine | awk -F'\t' '$2 == "maison" { print $1 }')"
says() { CONNECTION_UUID="$uuid" bash /usr/lib/NetworkManager/dispatcher.d/90-nexora-vpn "$@"; }
nexora-vpn up maison >/dev/null
check 'the time of the connection is known' 'says nxv0 up && sleep 1 && is "since=$(cat /run/nexora-vpn/$uuid)" && nexora-vpn status | grep "Depuis : moins d.une minute"'
check 'a connection that is not ours is left alone' '! CONNECTION_UUID=22222222-2222-4333-8444-555555555555 bash /usr/lib/NetworkManager/dispatcher.d/90-nexora-vpn nxv0 up || (( $(ls /run/nexora-vpn | wc -l) == 1 ))'
check 'the end too' 'nexora-vpn down && says nxv0 down && [[ ! -e /run/nexora-vpn/$uuid ]] && is state=off'
check 'only root can report' '! CONNECTION_UUID="$uuid" runuser -u builder -- nexora-vpn event up'
}

test_openvpn() {
openssl req -x509 -newkey rsa:2048 -nodes -keyout ca.key -out ca.crt -days 2 -subj /CN=ca >/dev/null 2>&1
openssl req -newkey rsa:2048 -nodes -keyout srv.key -out srv.csr -subj /CN=ovpn.test >/dev/null 2>&1
printf 'keyUsage=digitalSignature,keyEncipherment\nextendedKeyUsage=serverAuth\n' >ext
openssl x509 -req -in srv.csr -CA ca.crt -CAkey ca.key -CAcreateserial -days 2 -extfile ext -out srv.crt >/dev/null 2>&1
openvpn --genkey tls-crypt ta.key
# The server checks a password with spaces, ";" and "=" to catch bad quoting.
printf '#!/bin/bash\nmapfile -t line <"$1"\n[[ "${line[0]}" == sam && "${line[1]}" == "mot de passe;=1" ]]\n' >verify; chmod +x verify; chmod 755 "$work"
nexora-vpn import maison.conf >/dev/null; nexora-vpn import complet.conf --name "Tout protégé" >/dev/null
start_openvpn() {
    n openvpn --dev tuns0 --dev-type tun --proto udp --local 203.0.113.2 --port 1194 --server 10.77.0.0 255.255.255.0 --topology subnet --dh none --ca ca.crt --cert srv.crt --key srv.key --tls-crypt ta.key \
        --verify-client-cert none --username-as-common-name --script-security 2 --auth-user-pass-verify "$work/verify" via-file --tmp-dir /tmp --keepalive 2 8 --push "redirect-gateway def1" --push "dhcp-option DNS 10.77.0.1" >>ovpn.log 2>&1 & ov=$!
    until_true 15 'n ip address show tuns0 | grep -q 10.77.0.1'
    n dnsmasq --conf-file=/dev/null --pid-file= --no-daemon --no-resolv --no-hosts --bind-interfaces --listen-address=10.77.0.1 --except-interface=lo --log-queries "${names[@]}" >>ovpndns.log 2>&1 & ovd=$!
}
stop_openvpn() { pkill -P $ovd; kill $ovd; pkill -P $ov; kill $ov; sleep 1; } 2>/dev/null
start_openvpn
{ printf 'client\ndev tun\nproto udp\nremote ovpn.test 1194\nresolv-retry infinite\nnobind\npersist-key\npersist-tun\nremote-cert-tls server\nauth-user-pass\nup /tmp/evil\nca ca.crt\n<tls-crypt>\n'; cat ta.key; printf '</tls-crypt>\n'; } >bureau.ovpn
check 'OpenVPN: asks for the user name' 'nexora-vpn import bureau.ovpn </dev/null; [[ $? == 3 ]]'
echo mauvais | nexora-vpn import bureau.ovpn --user sam --name faux >/dev/null
check 'OpenVPN: wrong password' 'nexora-vpn up faux; code=$?; [[ $code == 5 || $code == 4 ]] && is state=off && site $four'
nexora-vpn remove faux >/dev/null
echo 'mot de passe;=1' | nexora-vpn import bureau.ovpn --user sam >ovpn-import.log 2>&1
check 'OpenVPN: import' 'cat ovpn-import.log; nexora-vpn list | grep "bureau  (OpenVPN, ovpn.test:1194)"'
check 'OpenVPN: the certificates are readable by root only' 'folder=/etc/NetworkManager/nexora-vpn; [[ "$(stat -c %a $folder)" == 700 && -n "$(find $folder -type f)" && -z "$(find $folder -type f -perm /077)" ]] && ! grep -r evil /etc/NetworkManager && ! grep -rF "mot de passe" /var/lib/nexora-vpn ovpn-import.log nm.log'
check 'OpenVPN: connect' 'nexora-vpn up bureau && is state=on'
listen ov4; site $four; on=$?; asked site.test
check 'OpenVPN: IPv4 and DNS go through the tunnel only' '(( on == 0 )) && silence ov4 && grep -q "query.*site.test" ovpndns.log'
nexora-vpn down >/dev/null; nexora-vpn protect on >/dev/null
check 'OpenVPN: connects with the lock' 'nexora-vpn up bureau && site $four'
listen ovlost; stop_openvpn; for _ in 1 2 3; do try_everything; sleep 1; done
check 'OpenVPN: server lost, nothing gets out' 'silence ovlost'
start_openvpn
check 'OpenVPN: the tunnel comes back' 'until_true 45 "is state=on && site $four 2" || { nexora-vpn up bureau && site $four; }'
nexora-vpn auto bureau on >/dev/null; nexora-vpn down >/dev/null
bash /usr/lib/NetworkManager/dispatcher.d/90-nexora-vpn lan0 up
check 'OpenVPN: automatic connection' 'until_true 30 "is state=on && site $four 2"'

export DISPLAY=:9 HOME=/root XDG_RUNTIME_DIR=/tmp/run GTK_THEME=Adwaita:dark LANG=C.UTF-8 NO_AT_BRIDGE=1
mkdir -p /tmp/run; Xvfb :9 -screen 0 1100x760x24 >/dev/null 2>&1 & sleep 1.5
nexora-vpn-center >gui.log 2>&1 & gui=$!
check 'window: opens' 'until_true 15 "xdotool search --onlyvisible --class nexora-vpn-center"'
sleep 3; import -window root "$shots/vpn-connected.png"
window="$(xdotool search --onlyvisible --class nexora-vpn-center | tail -n1)"
xdotool mousemove --window "$window" 110 205 click 1
check 'window: the button disconnects' 'until_true 15 "is state=off"'
sleep 3; import -window root "$shots/vpn-locked.png"
xdotool mousemove --window "$window" 110 205 click 1
check 'window: the button connects' 'until_true 45 "is state=on"'
check 'window: no error message' 'kill -0 $gui && ! grep -iE "critical|assert|segfault" gui.log'
kill $gui; head -n 5 gui.log
}

"test_$part"

nexora-vpn protect off >/dev/null
for name in maison "Tout protégé" bureau; do nexora-vpn remove "$name" >/dev/null; done
check 'removed: the list is empty' 'nexora-vpn list --machine; [[ -z "$(nexora-vpn list --machine)" ]]'
check 'removed: no key is left' '! { ls /etc/NetworkManager/system-connections | grep nexora; find /etc/NetworkManager/nexora-vpn -type f 2>/dev/null; } | grep .'
check 'removed: no tunnel is left' '! ip -o link | grep nxv'
check 'removed: the network works as before' 'until_true 5 normal || { ip -4 route; ip -6 route; cat /etc/resolv.conf; false; }'
if (( failed )); then echo "--- NetworkManager"; grep -iE "warn|error|vpn|nxv" nm.log | tail -n 40; tail -n 15 ovpn.log; fi
exit $failed
