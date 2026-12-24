# Runs inside the machine of bluetooth.sh, as root.
subject=bluetooth shots=/var/shots around=/tmp/around
mkdir -p $shots; : >/tmp/checks.log
check() {
    local begin=$SECONDS
    if (eval "$2") >/tmp/check.log 2>&1; then echo "ok   $subject: $1 ($((SECONDS - begin)) s)"
    else echo "FAIL $subject: $1" | tee -a /tmp/checks.log; tail -n 8 /tmp/check.log | cut -c1-300; echo "     on screen: $(ui read | tr '\n' '|' | cut -c1-600)"; fi
}
until_true() { local end=$((SECONDS + $1)); while (( SECONDS < end )); do eval "$2" && return; sleep 0.3; done; return 1; }
sam() {
    runuser -u sam -- env HOME=/home/sam DISPLAY=:9 XDG_RUNTIME_DIR=/run/sam DBUS_SESSION_BUS_ADDRESS=unix:path=/run/sam/bus XDG_CURRENT_DESKTOP=XFCE \
        LANG=C.UTF-8 GTK_THEME=Adwaita:dark "$@"
}
ui() { WAIT="${WAIT:-12}" sam python /opt/ui.py nexora-bluetooth-center "$@"; }
sees() { until_true "${2:-20}" "ui read | grep -F -- \"$1\""; }
gone() { until_true "${2:-20}" "! ui read | grep -F -- \"$1\""; }
shot() { import -display :9 -window root "$shots/$1.png"; }
sent() { printf '%s' "$2" >"$around/$1.typed"; }

modprobe hci_vhci || echo "FAIL $subject: no virtual adapter in this kernel"
install -d -o sam -g sam -m 700 /run/sam
Xvfb :9 -noreset -screen 0 1000x760x24 -nolisten tcp >/dev/null 2>&1 & sleep 2
sam dbus-daemon --session --address=unix:path=/run/sam/bus --fork
check 'the menu entry is valid' 'desktop-file-validate /usr/share/applications/nexora-bluetooth.desktop'

sam nexora-bluetooth-center >/tmp/gui.log 2>&1 & sleep 4
check 'a PC without Bluetooth is told so' 'sees "Pas de Bluetooth sur ce PC" 8'
shot 1-none
btmon -t >/tmp/btmon.log 2>&1 &
PYTHONDONTWRITEBYTECODE=1 /opt/bumble/bin/python /opt/bumble/devices.py $around >/tmp/devices.log 2>&1 & devices=$!
check 'an adapter that arrives later is seen' 'sees "Bluetooth allumé" 25'
bluetoothctl show | grep -E "Powered|Discovering|Pairable:" | sed 's/^/     /'
check 'the devices around appear by name' 'sees "Souris NEXORA" && sees "Clavier NEXORA" && sees "Capteur NEXORA"'
sleep 1; shot 2-around

echo "--- the same code on both sides"
check 'a mouse: the same code is shown on both' 'ui press "Associer Souris NEXORA" && sees "affiche le même code" && until_true 5 "[[ -s \"$around/Souris NEXORA.shown\" ]]" && ui read | grep -Fx "$(cat "$around/Souris NEXORA.shown")"'
shot 3-code
check 'a mouse: associated, connected, with its battery' 'ui press "Oui, c'"'"'est le même" && sees "Connecté  •  Batterie 87 %"'
sleep 1; shot 4-connected
check 'the service agrees' 'bluetoothctl info F0:F1:F2:F3:F4:01 | tr "\n" " " | grep "Paired: yes.*Trusted: yes.*Connected: yes"'
check 'disconnected' 'ui press "Déconnecter Souris NEXORA" && sees "Non connecté" && until_true 5 "bluetoothctl info F0:F1:F2:F3:F4:01 | grep \"Connected: no\""'
check 'connected again, without a code' 'ui press "Connecter Souris NEXORA" && sees "Batterie 87 %"'

echo "--- a code to type on the device"
check 'a keyboard: the PC shows a code' 'ui press "Associer Clavier NEXORA" && sees "Tape ce code sur « Clavier NEXORA »"'
code="$(ui read | grep -Ex '[0-9]{6}' | head -n 1)"; echo "     code: $code"; shot 5-keyboard
sent "Clavier NEXORA" "$code"
check 'a keyboard: associated once the code is typed' 'sees "Batterie 42 %"'

echo "--- a code to read on the device"
check 'a sensor: the PC asks for its code' 'ui press "Associer Capteur NEXORA" && sees "Écris le nombre affiché" && until_true 5 "[[ -s \"$around/Capteur NEXORA.shown\" ]]"'
check 'a sensor: a wrong code is refused, and it is said' 'ui type Code "$(( (10#$(cat "$around/Capteur NEXORA.shown") + 1) % 1000000 ))" && ui press Associer && sees "Le code n'"'"'est pas le bon"'
shot 6-wrong
check 'a sensor: the right code' 'sleep 2; rm -f "$around/Capteur NEXORA.shown"; ui press "Associer Capteur NEXORA" && sees "Écris le nombre affiché" && until_true 5 "[[ -s \"$around/Capteur NEXORA.shown\" ]]" && ui type Code "$(cat "$around/Capteur NEXORA.shown")" && ui press Associer && sees "Batterie 63 %"'
shot 7-three

echo "--- the rest"
check 'forgotten: asks first, then it is gone' 'ui press "Oublier Clavier NEXORA" && sees "Oublier « Clavier NEXORA »" && ui press Oublier && until_true 10 "! bluetoothctl info F0:F1:F2:F3:F4:02 | grep \"Paired: yes\""'
check 'visible for a phone, then not' 'ui press "Visible par les autres appareils" && until_true 5 "bluetoothctl show | grep \"Discoverable: yes\"" && ui press "Visible par les autres appareils" && until_true 5 "bluetoothctl show | grep \"Discoverable: no\""'
check 'turned off' 'ui press Bluetooth && sees "Bluetooth éteint" && bluetoothctl show | grep "Powered: no"'
shot 8-off
check 'turned on again: the mouse is still known' 'ui press Bluetooth && sees "Bluetooth allumé" && sees "Souris NEXORA"'
systemctl stop bluetooth
check 'the service stopped: it is said' 'sees "Le service Bluetooth est arrêté" 8'
systemctl start bluetooth
check 'the service is back: so is the window' 'sees "Souris NEXORA" 20'
check 'still able to answer a code after that' 'sees "Associer Clavier NEXORA" 25 && ui press "Associer Clavier NEXORA" && sees "Tape ce code sur « Clavier NEXORA »" && ui press Annuler && gone "Tape ce code"'
pid="$(pgrep -u sam -x nexora-bluetoot)"
echo "     memory: $(awk '/^Pss:/ { print $2 }' /proc/"$pid"/smaps_rollup) kB while it is open"
kill "$pid"
check 'closed: nothing searches any more' 'until_true 8 "bluetoothctl show | grep \"Discovering: no\""'
# Reading a widget that has just gone upsets the accessibility part of GTK itself:
# what it says at that same instant is not about this window.
check 'no error in the window' '! grep -iE "critical|segfault|warning" /tmp/gui.log | awk "/Atk-CRITICAL/ { seen[\$3] = 1; next } { line[NR] = \$0; when[NR] = \$3 } END { for (i in line) if (!(when[i] in seen)) print line[i] }" | grep .'
tail -n 5 /tmp/devices.log | cut -c1-300
# What went through the air, to read when something above failed.
[[ ! -s /tmp/checks.log ]] || cp /tmp/btmon.log $shots/radio.txt
kill $devices
echo "END bluetooth"
