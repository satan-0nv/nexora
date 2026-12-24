# Sourced by the tests of single applications: a new Arch container gets the real
# packages of NEXORA, a person called sam, and a virtual screen when asked.
#   prepare NAME PACKAGE...
set -uo pipefail
[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
src="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
failed=0 subject=''

check() {
    local begin=$SECONDS
    if (eval "$2") >/tmp/check.log 2>&1; then echo "ok   $subject: $1 ($((SECONDS - begin)) s)"
    else echo "FAIL $subject: $1"; tail -n 14 /tmp/check.log | cut -c1-400; failed=1; fi
}
# until_true SECONDS CONDITION
until_true() { local end=$((SECONDS + $1)); while (( SECONDS < end )); do eval "$2" && return; sleep 0.3; done; return 1; }

sam() {
    runuser -u sam -- env HOME=/home/sam DISPLAY=:9 XDG_RUNTIME_DIR=/run/sam DBUS_SESSION_BUS_ADDRESS=unix:path=/run/sam/bus XDG_SESSION_TYPE=x11 \
        XDG_CURRENT_DESKTOP=XFCE LANG=C.UTF-8 GTK_THEME=Adwaita:dark NO_AT_BRIDGE=1 "$@"
}
shot() { import -display :9 -window root "$shots/$1.png" 2>/dev/null || true; }

prepare() {
    subject="$1"; shift
    echo "::group::Packages"
    sed -i '/^NoExtract/d' /etc/pacman.conf
    pacman -Syu --noconfirm --needed base-devel meson gtk3 vte3 clang libbpf networkmanager networkmanager-openvpn nftables iproute2 polkit curl \
        sudo dbus xorg-server-xvfb xdotool imagemagick adwaita-icon-theme ttf-dejavu inter-font desktop-file-utils "$@" >/dev/null || exit 1
    useradd -m -s /bin/bash sam; useradd -m other
    cp -r "$src" /home/sam/src && chown -R sam: /home/sam/src
    runuser -u sam -- bash -c 'cd /home/sam/src/packaging/apps && PKGDEST=/tmp makepkg --force --nodeps' >/tmp/build.log 2>&1 || { tail -n 60 /tmp/build.log; exit 1; }
    grep -E "warning:|FAIL" /tmp/build.log | cut -c1-240 | head -n 20
    pacman -U --noconfirm --nodeps --nodeps /tmp/nexora-apps-*.pkg.tar.zst >/dev/null || exit 1
    rm -rf /home/sam/src
    echo "::endgroup::"
    install -d -o sam -g sam -m 700 /run/sam
    mkdir -p "$shots"
}

# A session of its own for sam: a screen, and the bus that programs talk on.
session() {
    Xvfb :9 -noreset -screen 0 "${1:-1280x800x24}" -nolisten tcp >/dev/null 2>&1 &
    sleep 1.5
    sam dbus-daemon --session --address=unix:path=/run/sam/bus --fork
}
